#pragma once

// UIContextCore's bodies: focus, tabbing, gates, selection and the
// shortcut walk, none of which knows what a host calls its actions.
// Included by context.h in header-only mode, and by src/lib/ui_context.cpp
// in compiled mode. See docs/compiled_mode.md.
//
// The trivial accessors stayed in the header. So did is_input_allowed and
// the mouse press and click questions, which hit testing asks per widget.

#include "context.h"

namespace afterhours {

namespace ui {

AH_DEF void UIContextCore::run_deferred() {
  if (deferred.empty())
    return;
  auto pending = std::move(deferred);
  deferred.clear();
  for (auto &fn : pending)
    if (fn)
      fn();
}

AH_DEF void UIContextCore::set_theme(const Theme &t) {
  theme = t;
  imm::ThemeDefaults::get().theme = t;
}

AH_DEF void UIContextCore::add_input_gate(const std::string &name,
                                          InputGate gate) {
  // Remove existing gate with same name first to avoid duplicates
  remove_input_gate(name);
  input_gates.emplace_back(name, std::move(gate));
}

AH_DEF void UIContextCore::remove_input_gate(const std::string &name) {
  input_gates.erase(
      std::remove_if(input_gates.begin(), input_gates.end(),
                     [&](const auto &pair) { return pair.first == name; }),
      input_gates.end());
}

AH_DEF std::string_view UIContextCore::selected_text() const {
  if (!has_selection())
    return "";
  OptEntity opt = UICollectionHolder::getEntityForID(text_selection_entity);
  if (!opt.valid() || !opt.asE().template has<HasLabel>())
    return "";
  const std::string &label = opt.asE().template get<HasLabel>().label;
  const text_selection::Range r = label_text_selection.range();
  if (r.start >= label.size())
    return "";
  return std::string_view(label).substr(
      r.start, std::min(r.length(), label.size() - r.start));
}

AH_DEF EntityID
UIContextCore::entity_by_debug_name(std::string_view name) const {
  const auto entity = EntityQuery<>(UICollectionHolder::get().collection,
                                    {.ignore_temp_warning = true})
                          .whereHasComponent<UIComponentDebug>()
                          .whereLambda([&](const Entity &e) {
                            return e.get<UIComponentDebug>().name() == name;
                          })
                          .gen_first();
  return entity ? entity.asE().id : ROOT;
}

AH_DEF EntityID UIContextCore::resolve_focus_target(EntityID id) const {
  if (id < 0)
    return id;
  OptEntity e = UICollectionHolder::getEntityForID(id);
  if (e.has_value() && e.asE().has<FocusProxy>())
    return e.asE().get<FocusProxy>().target;
  return id;
}

AH_DEF void UIContextCore::set_focus(EntityID id, FocusSource src,
                                     const std::source_location loc) {
  id = resolve_focus_target(id);
  // Only a change is news. try_to_grab re-asserts focus every frame, so
  // recording every write would report the grab and bury whatever actually
  // moved focus, which is the question worth answering. A pointer or
  // explicit write to the already-grabbed widget is news too: it's the
  // interaction that should finally show the ring.
  if (focus_id != id || src != FocusSource::Grab) {
    focus_source = src;
    if (src != FocusSource::Grab)
      focus_modality = src;
    if (src != FocusSource::Grab)
      has_interacted = true;
    focus_set_file = loc.file_name();
    focus_set_line = static_cast<int>(loc.line());
  }
  focus_id = id;
}

AH_DEF EntityHandle UIContextCore::capture_focus() const {
  if (focus_id == ROOT)
    return EntityHandle::invalid();
  OptEntity e = UICollectionHolder::getEntityForID(focus_id);
  return e.has_value() ? UICollectionHolder::handle_for(e.asE())
                       : EntityHandle::invalid();
}

AH_DEF bool UIContextCore::restore_focus(EntityHandle handle) {
  if (handle.is_invalid())
    return false;
  OptEntity e = UICollectionHolder::resolve(handle);
  if (!e.has_value())
    return false;
  Entity &target = e.asE();
  if (target.template is_missing<UIComponent>() ||
      target.template has_any<DoesNotTakeFocus, ShouldHide>())
    return false;
  set_focus(target.id, FocusSource::Explicit);
  return true;
}

AH_DEF std::string UIContextCore::focus_origin() const {
  const char *src = focus_source == FocusSource::Grab      ? "Grab"
                    : focus_source == FocusSource::Pointer ? "Pointer"
                                                           : "Explicit";
  if (!focus_set_file)
    return std::string(src) + " (never set)";
  const std::string path = focus_set_file;
  const size_t slash = path.find_last_of('/');
  return std::format("{} at {}:{}", src,
                     slash == std::string::npos ? path : path.substr(slash + 1),
                     focus_set_line);
}

AH_DEF bool UIContextCore::contains_in_subtree(EntityID ancestor,
                                               EntityID descendant) const {
  EntityID cur = descendant;
  for (int depth = 0; depth < 64 && cur != -1; depth++) {
    if (cur == ancestor)
      return true;
    OptEntity opt = UICollectionHolder::getEntityForID(cur);
    if (!opt.has_value() || !opt.asE().template has<UIComponent>())
      return false;
    cur = opt.asE().template get<UIComponent>().parent;
  }
  return false;
}

AH_DEF bool UIContextCore::is_right_click(EntityID id) const {
  if (pointer_owned_externally || !mouse.right_just_released)
    return false;
  if (contains_in_subtree(id, prev_hot_id))
    return true;
  warn_if_not_hit_testable(id, "is_right_click");
  return false;
}

AH_DEF bool UIContextCore::is_middle_click(EntityID id) const {
  if (pointer_owned_externally || !mouse.middle_just_released)
    return false;
  if (contains_in_subtree(id, prev_hot_id))
    return true;
  warn_if_not_hit_testable(id, "is_middle_click");
  return false;
}

AH_DEF bool UIContextCore::is_double_click(EntityID id) const {
  if (!mouse.just_released || mouse.click_count != 2)
    return false;
  if (contains_in_subtree(id, prev_hot_id))
    return true;
  warn_if_not_hit_testable(id, "is_double_click");
  return false;
}

AH_DEF bool UIContextCore::is_triple_click(EntityID id) const {
  if (!mouse.just_released || mouse.click_count != 3)
    return false;
  if (contains_in_subtree(id, prev_hot_id))
    return true;
  warn_if_not_hit_testable(id, "is_triple_click");
  return false;
}

AH_DEF void UIContextCore::active_if_mouse_inside(EntityID id,
                                                  RectangleType rect) {
  if (pointer_owned_externally || !is_input_allowed(id)) {
    return;
  }

  const bool hot_locked =
      mouse.left_down && active_id != ROOT && active_id != FAKE;
  if (hot_locked) {
    if (is_active(id))
      set_hot(id);
    return;
  }

  if (is_mouse_inside(mouse.pos, rect)) {
    set_hot(id);
    if (is_active(ROOT) && mouse.left_down) {
      set_active(id);
    }
  }
}

AH_DEF void UIContextCore::reset_core() {
  focus_id = ROOT;
  visual_focus_id = ROOT;
  last_processed = ROOT;
  hot_id = ROOT;
  active_id = ROOT;
  clear_text_selection();
  pointer_owned_externally = false;
  // Pristine, not just unfocused: has_interacted/focus_modality left set
  // would draw (or suppress) a ring the fresh context would not.
  has_interacted = false;
  focus_modality = FocusSource::Grab;
  focused_ids.clear();
  focus_order.clear();
  prev_focus_index = -1;
  render_cmds.clear();
  input_gates.clear();
}

AH_DEF void UIContextCore::try_to_grab(EntityID id, UIActionPort actions) {
  focused_ids.insert(id);
  if (!has_focus(ROOT))
    return;
  if (grab_initial_focus) {
    // Grab, not Explicit: this runs every frame for whichever widget happens
    // to be first, and Grab never sets the modality, so the automatic grab
    // does not light the focus ring or count as interaction.
    set_focus(id, FocusSource::Grab);
    return;
  }
  if (pressed_forward_navigation(actions))
    set_focus(id, FocusSource::Explicit);
}

AH_DEF bool UIContextCore::pressed_forward_navigation(UIActionPort actions) {
  if (actions.pressed(UIAction::WidgetNext))
    return true;
  if (theme.arrows_tab && actions.pressed(UIAction::WidgetDown))
    return true;
  return false;
}

AH_DEF void UIContextCore::warn_if_not_hit_testable(EntityID id,
                                                    const char *query) const {
  OptEntity opt = UICollectionHolder::getEntityForID(id);
  if (!opt.has_value())
    return;
  const Entity &e = opt.asE();
  if (e.has_any<HasClickListener, HasDragListener, Hoverable>())
    return; // hot could have landed here; the click was simply elsewhere
  warn_once(id,
            "{}({}) will never fire: this element has no click "
            "or drag listener, so hit-testing never selects it. Put the "
            "check on the button/row the user actually clicks.",
            query, id);
}

AH_DEF bool UIContextCore::mouse_activates(EntityID id) const {
  ClickActivationMode activation_mode = theme.click_activation_mode;
  if (OptEntity opt_ent = UICollectionHolder::getEntityForID(id);
      opt_ent.has_value() && opt_ent.asE().has<HasClickActivationMode>()) {
    activation_mode = opt_ent.asE().get<HasClickActivationMode>().mode;
  }
  return activation_mode == ClickActivationMode::Press ? is_mouse_press(id)
                                                       : is_mouse_click(id);
}

AH_DEF bool UIContextCore::dispatch_shortcut_to_focus(int wanted) {
  EntityID cur = focus_id;
  for (int depth = 0; depth < 64 && cur != ROOT && cur >= 0; depth++) {
    OptEntity opt = UICollectionHolder::getEntityForID(cur);
    if (!opt.has_value())
      break;
    Entity &e = opt.asE();
    if (is_input_allowed(cur) && e.template has<HasShortcuts>() &&
        e.template get<HasShortcuts>().dispatch(wanted, e))
      return true;
    if (!e.template has<UIComponent>())
      break;
    cur = e.template get<UIComponent>().parent;
  }
  return false;
}

AH_DEF bool UIContextCore::focused_consumes_directional_input() const {
  if (focus_id == ROOT)
    return false;
  OptEntity opt = UICollectionHolder::getEntityForID(focus_id);
  return opt.valid() && opt.asE().template has<ConsumesDirectionalInput>();
}

AH_DEF bool UIContextCore::is_tab_focusable(const Entity &e) const {
  if (!e.template has_any<HasClickListener, HasDragListener,
                          HasLeftRightListener>())
    return false;
  if (e.template has_any<SkipWhenTabbing, DoesNotTakeFocus, ShouldHide>())
    return false;
  EntityID cur_id = e.id;
  for (int depth = 0; depth < 64 && cur_id >= 0; ++depth) {
    OptEntity cur = UICollectionHolder::getEntityForID(cur_id);
    if (!cur.valid())
      break;
    if (cur.asE().template has<Inert>())
      return false;
    if (!cur.asE().template has<UIComponent>())
      break;
    cur_id = cur.asE().template get<UIComponent>().parent;
  }
  if (e.template is_missing<UIComponent>() ||
      e.template get<UIComponent>().skip_when_tabbing ||
      !e.template get<UIComponent>().was_rendered_to_screen)
    return false;
  return is_input_allowed(e.id);
}

AH_DEF std::vector<EntityID> UIContextCore::build_tab_order() const {
  std::vector<EntityID> order;
  std::set<EntityID> visited;
  const auto visit = [&](auto &&self, Entity &entity) -> void {
    if (!visited.insert(entity.id).second)
      return;
    if (is_tab_focusable(entity))
      order.push_back(entity.id);
    if (!entity.template has<UIComponent>())
      return;
    for (EntityID child_id : entity.get<UIComponent>().children) {
      OptEntity child = UICollectionHolder::getEntityForID(child_id);
      if (child.has_value() && child.asE().template has<UIComponent>())
        self(self, child.asE());
    }
  };
  for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
    if (e && e->template has<UIComponent>() &&
        e->get<UIComponent>().parent == -1)
      visit(visit, *e);
  }
  for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
    if (e && !visited.contains(e->id) && is_tab_focusable(*e))
      order.push_back(e->id);
  }
  return order;
}

AH_DEF EntityID UIContextCore::nearest_focus_scope(EntityID id) const {
  EntityID cur = id;
  for (int depth = 0; depth < 64 && cur >= 0; ++depth) {
    OptEntity opt = UICollectionHolder::getEntityForID(cur);
    if (!opt.valid())
      return ROOT;
    Entity &e = opt.asE();
    if (e.template has<FocusScope>())
      return e.id;
    if (!e.template has<UIComponent>())
      return ROOT;
    cur = e.get<UIComponent>().parent;
  }
  return ROOT;
}

AH_DEF std::vector<EntityID>
UIContextCore::tab_order_for(EntityID focused,
                             const std::vector<EntityID> &order) const {
  const EntityID scope = nearest_focus_scope(focused);
  if (scope == ROOT)
    return order;
  std::vector<EntityID> scoped;
  for (EntityID id : order)
    if (nearest_focus_scope(id) == scope)
      scoped.push_back(id);
  return scoped;
}

AH_DEF void UIContextCore::move_focus(int dir) {
  const std::vector<EntityID> order = build_tab_order();
  focus_order = order;
  const std::vector<EntityID> scoped = tab_order_for(focus_id, order);
  if (scoped.empty())
    return;
  const auto it = std::find(scoped.begin(), scoped.end(), focus_id);
  if (it == scoped.end()) {
    set_focus(dir < 0 ? scoped.back() : scoped.front(), FocusSource::Explicit);
    return;
  }
  const long n = static_cast<long>(scoped.size());
  const long idx = (static_cast<long>(it - scoped.begin()) + dir) % n;
  set_focus(scoped[static_cast<size_t>(idx < 0 ? idx + n : idx)],
            FocusSource::Explicit);
}

AH_DEF void UIContextCore::process_tabbing(EntityID id, UIActionPort actions) {
  if (has_focus(id)) {
    // Arrow Up/Down move focus just like Tab / Shift+Tab, EXCEPT when the
    // focused element owns them (a tray stepping its children, a spinbox
    // adjusting a value) or the app has taken them over wholesale.
    const bool arrows_navigate =
        theme.arrows_tab && !focused_consumes_directional_input();
    bool forward = false, backward = false;
    // The nesting is the old if constexpr shape, not an accident: an enum
    // without WidgetNext never had its WidgetDown consumed here, and a
    // port that answered both would start eating arrows it used to leave.
    if (actions.has(UIAction::WidgetNext)) {
      forward = actions.pressed(UIAction::WidgetNext);
      if (arrows_navigate && actions.pressed(UIAction::WidgetDown))
        forward = true;
    }
    if (actions.has(UIAction::WidgetBack)) {
      backward = actions.pressed(UIAction::WidgetBack);
      if (arrows_navigate && actions.pressed(UIAction::WidgetUp))
        backward = true;
    }
    if (forward) {
      const bool reverse = actions.is_held_down(UIAction::WidgetMod);
      move_focus(reverse ? -1 : 1);
    } else if (backward) {
      move_focus(-1);
    }
  }
  last_processed = id;
}

} // namespace ui

} // namespace afterhours
