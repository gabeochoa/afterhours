#pragma once


#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/menu.h>

#include <functional>
#include <string>
#include <vector>

namespace menu_test_driver {
using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

// A frame in app order: submenus live on what input resolved after
// last frame's layout, so building and laying out isn't enough.
struct MenuDriver {
  ImmTestHarness h;
  std::vector<MenuItem> items;
  Vector2Type at{100.f, 80.f};
  ComponentConfig config =
      ComponentConfig{}.with_size(ComponentSize{pixels(220), pixels(30)});
  bool open = false;
  bool dropdown = false;
  bool plain = false;
  bool trigger = true;
  MenuSelection chosen;
  int chosen_index = kNoMenuSelection;
  float dt = 1.f / 60.f;
  ui_test::TestInputAction staged = ui_test::TestInputAction::None;
  std::function<void(ImmTestHarness &)> backdrop;
  // Set by the injector case to sample real injected input instead.
  std::function<void(MenuDriver &)> sample_input;

  explicit MenuDriver(
      std::vector<MenuItem> menu_items, Vector2Type where = {100.f, 80.f},
      ComponentConfig menu_config = ComponentConfig{}.with_size(
          ComponentSize{pixels(220), pixels(30)}))
      : items(std::move(menu_items)), at(where), config(menu_config) {
    EntityHelper::registerSingleton<UIContext<ui_test::TestInputAction>>(
        h.context_entity());
    frame(); // the trigger alone, so the menu has a focus to give back
    open = true;
    frame();
  }
  ~MenuDriver() {
    EntityHelper::get_default_collection().singletonMap.erase(
        components::get_type_id<UIContext<ui_test::TestInputAction>>());
  }

  UIContext<ui_test::TestInputAction> &ctx() { return h.context(); }

  MenuSelection frame() {
    auto &c = ctx();
    h.begin_frame();
    if (sample_input) {
      sample_input(*this);
    } else {
      c.render_cmds.clear();
      c.focus_order.clear();
      c.dt = dt;
      c.prev_hot_id = c.hot_id;
      c.prev_active_id = c.active_id;
      c.hot_id = c.ROOT;
      c.focus_source = FocusSource::Grab;
      c.last_action = staged;
      staged = ui_test::TestInputAction::None;
    }

    if (backdrop)
      backdrop(h);
    // One call site, or switching entry points would build a second menu.
    auto menu_ep = mk(h.root(), 0);
    if (dropdown) {
      ComponentConfig placed = config;
      placed.with_absolute_position(at.x, at.y);
      chosen = dropdown_menu_selection(c, menu_ep, "File", items, open,
                                       placed);
    } else {
      if (trigger)
        button(c, mk(h.root(), 9),
               ComponentConfig{}
                   .with_label("File")
                   .with_size(ComponentSize{pixels(90), pixels(30)})
                   .with_absolute_position(20.f, 16.f)
                   .with_debug_name("menu_trigger"));
      if (plain) {
        chosen_index =
            context_menu(c, menu_ep, items, at, open, config);
        chosen = {};
      } else {
        chosen =
            context_menu_selection(c, menu_ep, items, at, open, config);
      }
    }
    h.layout_only();
    // layout_only marks closed panels rendered; they'd rejoin the tab order.
    for (const auto &e : h.coll.get_entities())
      if (e && e->has<UIComponent>())
        e->get<UIComponent>().was_rendered_to_screen = false;
    for (const auto &cmd : c.render_cmds) {
      auto e = UICollectionHolder::getEntityForID(cmd.id);
      if (e.valid() && e.asE().has<UIComponent>())
        e.asE().get<UIComponent>().was_rendered_to_screen = true;
    }

    HandleTabbing<ui_test::TestInputAction> tabbing;
    tabbing.context = &c;
    tabbing.once(dt);
    for (const auto &e : h.coll.get_entities())
      if (e && e->has<UIComponent>())
        tabbing.for_each_with(*e, e->get<UIComponent>(), dt);
    ResolveHitTarget<ui_test::TestInputAction> resolver;
    resolver.context = &c;
    resolver.resolve();
    HandleClicks<ui_test::TestInputAction> clicks;
    clicks.context = &c;
    for (const auto &e : h.coll.get_entities())
      if (e && e->has<UIComponent>() && e->has<HasClickListener>())
        clicks.for_each_with(*e, e->get<UIComponent>(),
                             e->get<HasClickListener>(), dt);
    HandleTrayNavigation<ui_test::TestInputAction> trays;
    trays.context = &c;
    for (const auto &e : h.coll.get_entities())
      if (e && e->has<UIComponent>() && e->has<HasTray>())
        trays.for_each_with(*e, e->get<UIComponent>(), e->get<HasTray>(), dt);
    ComputeVisualFocusId<ui_test::TestInputAction> visual;
    visual.for_each_with(h.context_entity(), c, dt);
    EndUIContextManager<ui_test::TestInputAction> end;
    end.for_each_with(h.context_entity(), c, dt);

    c.all_actions.reset();
    c.all_actions_repeat.reset();
    c.mouse.just_pressed = false;
    c.mouse.just_released = false;
    c.mouse.moved_this_frame = false;
    return chosen;
  }

  MenuSelection key(ui_test::TestInputAction action) {
    staged = action;
    return frame();
  }
  MenuSelection down() { return key(ui_test::TestInputAction::WidgetDown); }
  MenuSelection up() { return key(ui_test::TestInputAction::WidgetUp); }
  MenuSelection left() { return key(ui_test::TestInputAction::WidgetLeft); }
  MenuSelection right() { return key(ui_test::TestInputAction::WidgetRight); }
  MenuSelection escape() { return key(ui_test::TestInputAction::MenuBack); }
  MenuSelection enter() {
    key(ui_test::TestInputAction::WidgetPress);
    return frame(); // the press resolves after layout, the menu reads it next
  }

  // Includes the one-frame lag every hover query has.
  MenuSelection move_to(float x, float y) {
    ctx().mouse.pos = {x, y};
    ctx().mouse.moved_this_frame = true;
    frame();
    return frame();
  }
  MenuSelection hover(const char *name) {
    const RectangleType r = rect(name);
    return move_to(r.x + r.width * 0.5f, r.y + r.height * 0.5f);
  }
  MenuSelection press_at(float x, float y) {
    ctx().mouse.pos = {x, y};
    ctx().mouse.left_down = true;
    ctx().mouse.just_pressed = true;
    ctx().mouse.press_moved = false;
    return frame();
  }
  MenuSelection release() {
    ctx().mouse.left_down = false;
    ctx().mouse.just_released = true;
    return frame();
  }
  MenuSelection click(const char *name) {
    const RectangleType r = rect(name);
    press_at(r.x + r.width * 0.5f, r.y + r.height * 0.5f);
    return release();
  }
  MenuSelection rest(float seconds) {
    MenuSelection out;
    for (float waited = 0.f; waited < seconds; waited += dt)
      out = frame();
    return out;
  }

  UIComponent *built(const char *name) {
    UIComponent *cmp = h.find(name);
    return cmp && cmp->was_rendered_to_screen ? cmp : nullptr;
  }
  // On screen, scroll included.
  RectangleType rect(const char *name) {
    UIComponent *cmp = built(name);
    if (!cmp)
      return {};
    auto e = UICollectionHolder::getEntityForID(cmp->id);
    return e.valid() ? ui::detail::apply_ancestor_transform(e.asE(),
                                                             cmp->rect())
                     : cmp->rect();
  }
  Entity *entity(const char *name) {
    UIComponent *cmp = built(name);
    if (!cmp)
      return nullptr;
    auto e = UICollectionHolder::getEntityForID(cmp->id);
    return e.valid() ? &e.asE() : nullptr;
  }
  HasMenuState &state() {
    for (const auto &e : h.coll.get_entities())
      if (e && e->has<HasMenuState>())
        return e->get<HasMenuState>();
    return h.root().addComponent<HasMenuState>();
  }
  int levels() { return static_cast<int>(state().panels.size()); }
  void reopen() {
    open = false;
    frame();
    open = true;
    frame();
  }
};

inline std::vector<MenuItem> nested_sample() {
  return {
      MenuItem{"Open", "Cmd+O", false, false},
      MenuItem::submenu(
          "Export",
          {MenuItem{"PDF", "", false, false},
           MenuItem::check("Word document", true, "Cmd+E"),
           MenuItem::submenu("More formats",
                             {MenuItem{"Plain text", "", false, false},
                              MenuItem{"HTML", "", false, false},
                              MenuItem::submenu(
                                  "Archive",
                                  {MenuItem{"Zip", "", false, false},
                                   MenuItem{"Tar", "", false, false}})}),
           MenuItem{"Print", "Cmd+P", false, false}}),
      MenuItem::submenu("Share", {MenuItem{"Copy link", "", false, false},
                                  MenuItem{"Mail", "", false, false}}),
      MenuItem::sep(),
      MenuItem{"Quit", "Cmd+Q", false, false},
  };
}

} // namespace menu_test_driver
