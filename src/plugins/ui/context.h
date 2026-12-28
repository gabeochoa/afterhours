#pragma once

#include <format>
#include <source_location>

// TODO: Consider using C++20 concepts for type constraints in this plugin.
// See e2e_testing/concepts.h for examples (HasPosition, MouseStateLike, etc.)
// Potential uses:
// - Concept for mouse position types (instead of hard-coding
// input::MousePosition)
// - Concept for rectangle types (instead of RectangleType)
// - Concept for input action enums (instead of template parameter)

#include <algorithm>
#include <bitset>
#include <cmath>
#include <functional>
#if __has_include(<magic_enum/magic_enum.hpp>)
#include <magic_enum/magic_enum.hpp>
#else
#include "../../../vendor/magic_enum/magic_enum.hpp"
#endif
#include <set>
#include <string_view>
#include <vector>

#include "../../drawing_helpers.h"
#include "../../ecs.h"
#include "../../logging.h"
#include "../../warn_once.h"
#include "../input_system.h"
#include "components.h"
#include "mouse_pointer.h"
#include "text_selection.h"
#include "theme.h"
#include "ui_collection.h"
// UIComponent, for the parent-chain walk in contains_in_subtree. Not pulled in
// transitively: a TU including ui.h directly reaches context.h first.
#include "ui_core_components.h"

namespace afterhours {

namespace ui {

/// Every action name the UI plugin looks up. Apps supplying their own
/// InputAction enum must define all of these; use this one unless you need UI
/// actions fused with game bindings. Pinned by tests/setup_test.cpp.
enum struct DefaultAction {
  None,
  // Focus movement and activation.
  WidgetMod,
  WidgetNext,
  WidgetBack,
  WidgetPress,
  WidgetLeft,
  WidgetRight,
  WidgetUp,
  WidgetDown,
  MenuBack,
  // Optional, like every name here is resolved: a host enum without them
  // simply has no keyboard scrolling.
  ScrollPageUp,
  ScrollPageDown,
  ScrollHome,
  ScrollEnd,
  // Text editing — referenced by the text_input/text_area systems.
  TextBackspace,
  TextCopy,
  TextCut,
  TextDelete,
  TextDeleteWordBack,
  TextDeleteWordForward,
  TextDeleteLineBack,
  TextDeleteLineForward,
  TextEnd,
  TextHome,
  TextPaste,
  TextRedo,
  TextSelectAll,
  TextSelectLeft,
  TextSelectRight,
  TextUndo,
  TextWordLeft,
  TextWordRight,
};

static inline bool is_mouse_inside(const input::MousePosition &mouse_pos,
                                   const RectangleType &rect) {
  return mouse_pos.x >= rect.x && mouse_pos.x <= rect.x + rect.width &&
         mouse_pos.y >= rect.y && mouse_pos.y <= rect.y + rect.height;
}

struct RenderInfo {
  EntityID id;
  int layer = 0;
};

// Mark an element as owning WidgetUp/WidgetDown while it is focused, so the
// arrows do whatever the widget means by them -- adjust a value (spinbox),
// step a list (tray) -- instead of moving focus off it.
//
// A host enum may also declare ValueUp and ValueDown. Those drive a
// HasValueListener instead, so they never take these keys away from a tray,
// a text field, or anything else that consumes directional input.
struct ConsumesDirectionalInput : BaseComponent {};

// Former name, from when a tray stepping its children had to pretend to be a
// value widget to get the arrow keys.
using AcceptsValueInput = ConsumesDirectionalInput;

// Who last claimed focus this frame. Hover-follow must not overwrite a focus
// move that something asked for on purpose (a game's own arrow-key nav, a test
// harness, process_tabbing) -- but it must still win over `Grab`, the ordinary
// per-frame re-grab in try_to_grab, which happens every frame regardless.
enum struct FocusSource {
  Grab,
  Pointer,
  Explicit,
  // Given back where it was: a pane switch, a modal closing. Not a new
  // arrival, so a text field keeps its caret instead of selecting all and
  // a select-on-focus widget is not clicked by coming back.
  Restore
};

// The focusable ids for one frame, in a flat buffer that keeps its
// capacity. This was a std::set cleared and refilled every frame, which
// cost a tree-node allocation per focusable widget.
struct FocusedIdSet {
  std::vector<EntityID> ids;
  void insert(EntityID id) {
    if (!contains(id))
      ids.push_back(id);
  }
  [[nodiscard]] bool contains(EntityID id) const {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
  }
  void clear() { ids.clear(); }
  [[nodiscard]] bool empty() const { return ids.empty(); }
  [[nodiscard]] std::size_t size() const { return ids.size(); }
  [[nodiscard]] std::size_t capacity() const { return ids.capacity(); }
  auto begin() { return ids.begin(); }
  auto end() { return ids.end(); }
  auto begin() const { return ids.begin(); }
  auto end() const { return ids.end(); }
  FocusedIdSet &operator=(std::initializer_list<EntityID> init) {
    ids = init;
    return *this;
  }
  bool operator==(const FocusedIdSet &) const = default;
};

// Forward declaration - full type in styling_defaults.h
namespace imm {
struct UIStylingDefaults;
} // namespace imm

// final for the same reason as FontManager: the render systems look it up
// with has_child_of on every entity, every frame.
template <typename InputAction> struct UIContext final : BaseComponent {
  using value_type = InputAction;

  // TODO move to input system
  using InputBitset = std::bitset<magic_enum::enum_count<InputAction>()>;

  EntityID ROOT = -1;
  EntityID FAKE = -2;

  FocusedIdSet focused_ids;
  std::vector<EntityID> focus_order;

  EntityID text_selection_entity = ROOT;
  text_selection::Selection label_text_selection;
  int prev_focus_index = -1;

  EntityID hot_id = ROOT;          // hot means the mouse is over this element
  EntityID prev_hot_id = ROOT;     // previous frame's hot_id (for animations)
  EntityID focus_id = ROOT;        // current actual focused element
  EntityID visual_focus_id = ROOT; // the element the ring should be drawn on
  EntityID active_id =
      ROOT; // active means the element is being interacted with
  EntityID prev_active_id = ROOT; // previous frame's active_id (for animations)
  EntityID last_processed =
      ROOT; // last element that was processed (used for reverse tabbing)
  // Reset to Grab each frame in BeginUIContextManager; see FocusSource.
  FocusSource focus_source = FocusSource::Grab;
  // The source that last MOVED focus, kept across frames (focus_source is
  // reset every frame, so it cannot answer for the current holder). Drives
  // :focus-visible: pointer-given focus draws no ring.
  FocusSource focus_modality = FocusSource::Grab;
  // The ring stays off until something is actually interacted with. try_to_grab
  // re-grabs focus every frame for whichever widget is first, so without this
  // an app opens with a ring around a row nobody touched.
  bool has_interacted = false;
  bool grab_initial_focus = true;
  const char *focus_set_file = nullptr;
  int focus_set_line = 0;

  bool pointer_owned_externally = false;

  void claim_pointer_ownership() {
    pointer_owned_externally = true;
    hot_id = prev_hot_id = active_id = prev_active_id = ROOT;
  }
  void release_pointer_ownership() { pointer_owned_externally = false; }
  [[nodiscard]] bool pointer_is_owned_externally() const {
    return pointer_owned_externally;
  }

  MousePointerState mouse;
  InputAction last_action = InputAction::None;
  uint8_t last_action_modifiers = 0;
  InputBitset all_actions;
  InputBitset all_actions_repeat;
  std::vector<std::string> value_problems;

  // Screen dimensions in pixels, set each frame by the layout system.
  // Used by rendering to resolve ScreenPercent font sizes.
  float screen_width = 0.f;
  float screen_height = 0.f;

  Theme theme;

  // Teardown a handler asks for inline would free what it is running inside.
  std::vector<std::function<void()>> deferred;

  void defer(std::function<void()> fn) { deferred.push_back(std::move(fn)); }

  // Copies first, so a callback may defer more work.
  void run_deferred() {
    if (deferred.empty())
      return;
    auto pending = std::move(deferred);
    deferred.clear();
    for (auto &fn : pending)
      if (fn)
        fn();
  }

  // Prefer this over assigning `theme` directly. Colour resolution and layout
  // metrics are read through ThemeDefaults by code that cannot see this
  // context, so the setter pushes there too and the change applies to sizing
  // as well as to colour. It lasts one frame: ThemeDefaults::begin_frame
  // restores the app's configured theme, so a per-screen theme cannot leak
  // into whatever renders next.
  void set_theme(const Theme &t) {
    theme = t;
    imm::ThemeDefaults::get().theme = t;
  }

  // Per-screen scaling mode override. If set, overrides the app-wide default
  // from UIStylingDefaults. Components can further override via
  // ComponentConfig::with_scaling_mode().
  std::optional<ScalingMode> scaling_mode;

  // Convenience accessor to the UIStylingDefaults singleton.
  // Defined in component_init.h (which has the full type).
  static imm::UIStylingDefaults &styling_defaults();

  // Delta time for animation updates (set each frame)
  float dt = 0.0f;

  enum struct DismissalKind { App, Menu, Popover, Modal };
  struct DismissalLayer {
    EntityID owner = -1;
    EntityID panel = -1;
    DismissalKind kind = DismissalKind::App;
  };
  std::vector<DismissalLayer> dismissal_layers;
  bool dismissal_press_claimed = false;

  void begin_dismissal_frame() { dismissal_press_claimed = false; }

  void prune_dismissal_layers() {
    std::erase_if(dismissal_layers, [](const DismissalLayer &layer) {
      return !UICollectionHolder::getEntityForID(layer.owner).valid();
    });
  }

  void push_dismissal_layer(EntityID owner, EntityID panel,
                            DismissalKind kind = DismissalKind::App) {
    if (owner < 0)
      return;
    prune_dismissal_layers();
    for (auto &layer : dismissal_layers)
      if (layer.owner == owner) {
        layer.panel = panel;
        layer.kind = kind;
        return;
      }
    dismissal_layers.push_back({owner, panel, kind});
  }

  void remove_dismissal_layer(EntityID owner) {
    std::erase_if(dismissal_layers, [owner](const DismissalLayer &layer) {
      return layer.owner == owner;
    });
  }

  [[nodiscard]] std::optional<DismissalLayer> dismissal_top() {
    prune_dismissal_layers();
    if (dismissal_layers.empty())
      return std::nullopt;
    return dismissal_layers.back();
  }

  [[nodiscard]] bool is_dismissal_top(EntityID owner) {
    const auto top = dismissal_top();
    return !top || top->owner == owner;
  }

  bool dismissal_escape(EntityID owner) {
    if (!is_dismissal_top(owner))
      return false;
    if constexpr (magic_enum::enum_contains<InputAction>("MenuBack")) {
      return pressed(InputAction::MenuBack);
    } else {
      return false;
    }
  }

  bool dismissal_outside_press(EntityID owner, bool press_inside) {
    if (!mouse.just_pressed) {
      dismissal_press_claimed = false;
      return false;
    }
    if (press_inside || dismissal_press_claimed || !is_dismissal_top(owner))
      return false;
    dismissal_press_claimed = true;
    return true;
  }

  // Input gates - systems can register functions that control whether
  // an entity should receive input. All gates must return true for input
  // to be allowed. Use add_input_gate/remove_input_gate to manage.
  using InputGate = std::function<bool(EntityID)>;
  std::vector<std::pair<std::string, InputGate>> input_gates;

  // Add a named input gate (returns false to block input for an entity)
  void add_input_gate(const std::string &name, InputGate gate) {
    // Remove existing gate with same name first to avoid duplicates
    remove_input_gate(name);
    input_gates.emplace_back(name, std::move(gate));
  }

  // Remove an input gate by name
  void remove_input_gate(const std::string &name) {
    input_gates.erase(
        std::remove_if(input_gates.begin(), input_gates.end(),
                       [&](const auto &pair) { return pair.first == name; }),
        input_gates.end());
  }

  // Check if all gates allow input for this entity
  [[nodiscard]] bool is_input_allowed(EntityID id) const {
    return std::all_of(input_gates.begin(), input_gates.end(),
                       [id](const auto &pair) { return pair.second(id); });
  }

  [[nodiscard]] bool has_selection() const {
    return text_selection_entity != ROOT &&
           label_text_selection.has_selection();
  }
  [[nodiscard]] text_selection::Range selection_range() const {
    return label_text_selection.range();
  }
  void set_text_selection(EntityID id, size_t anchor, size_t cursor) {
    text_selection_entity = id;
    label_text_selection.anchor = anchor;
    label_text_selection.cursor = cursor;
  }
  void clear_text_selection() {
    text_selection_entity = ROOT;
    label_text_selection.collapse_to(0);
  }
  [[nodiscard]] std::string_view selected_text() const {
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

  [[nodiscard]] bool is_hot(EntityID id) const { return hot_id == id; };
  [[nodiscard]] bool is_active(EntityID id) const { return active_id == id; };
  // For animations: check previous frame's state (since current frame state
  // isn't set until HandleClicks runs after screen rendering)
  [[nodiscard]] bool was_hot(EntityID id) const { return prev_hot_id == id; };
  [[nodiscard]] bool was_active(EntityID id) const {
    return prev_active_id == id;
  };
  void set_hot(EntityID id) { hot_id = id; }
  void set_active(EntityID id) { active_id = id; }

  bool has_focus(EntityID id) const { return focus_id == id; }

  [[nodiscard]] EntityID entity_by_debug_name(std::string_view name) const {
    const auto entity = EntityQuery<>(UICollectionHolder::get().collection,
                                      {.ignore_temp_warning = true})
                            .whereHasComponent<UIComponentDebug>()
                            .whereLambda([&](const Entity &e) {
                              return e.get<UIComponentDebug>().name() == name;
                            })
                            .gen_first();
    return entity ? entity.asE().id : ROOT;
  }

  // Hover/focus by debug name, for render and game systems that know a
  // widget's name but not its entity. A name no entity carries is false.
  [[nodiscard]] bool is_hovered(std::string_view name) const {
    const EntityID id = entity_by_debug_name(name);
    return id != ROOT && is_hot(id);
  }
  [[nodiscard]] bool is_focused(std::string_view name) const {
    const EntityID id = entity_by_debug_name(name);
    return id != ROOT && has_focus(id);
  }
  // True when the focus ring sits on the named element (visual_focus_id,
  // which follows focus clusters, trays and :focus-visible).
  [[nodiscard]] bool is_focus_visible(std::string_view name) const {
    const EntityID id = entity_by_debug_name(name);
    return id != ROOT && visual_focus_id == id;
  }
  // Records WHERE focus was set, not just that it was. A screen whose Tab
  // order breaks has to find the last writer, and nothing reported it: the
  // search was guess-and-rebuild. File and line rather than a built string,
  // so this stays free enough to leave on.
  EntityID resolve_focus_target(EntityID id) const {
    if (id < 0)
      return id;
    OptEntity e = UICollectionHolder::getEntityForID(id);
    if (e.has_value() && e.asE().has<FocusProxy>())
      return e.asE().get<FocusProxy>().target;
    return id;
  }

  [[nodiscard]] EntityID tray_parent_of(EntityID id) const {
    if (id < 0)
      return ROOT;
    OptEntity opt = UICollectionHolder::getEntityForID(id);
    if (!opt.valid() || !opt.asE().template has<UIComponent>())
      return ROOT;
    const EntityID parent = opt.asE().template get<UIComponent>().parent;
    if (parent < 0)
      return ROOT;
    OptEntity parent_opt = UICollectionHolder::getEntityForID(parent);
    return parent_opt.valid() && parent_opt.asE().template has<HasTray>()
               ? parent
               : ROOT;
  }

  // Ancestors only, so a clickable group root stays its own stop.
  [[nodiscard]] EntityID nearest_focus_group(EntityID id) const {
    EntityID cur = id;
    for (int depth = 0; depth < 64 && cur >= 0; ++depth) {
      OptEntity opt = UICollectionHolder::getEntityForID(cur);
      if (!opt.valid() || !opt.asE().template has<UIComponent>())
        return ROOT;
      cur = opt.asE().template get<UIComponent>().parent;
      if (cur < 0)
        return ROOT;
      OptEntity parent = UICollectionHolder::getEntityForID(cur);
      if (!parent.valid())
        return ROOT;
      if (parent.asE().template has<FocusGroup>())
        return cur;
    }
    return ROOT;
  }

  void set_focus(EntityID id, FocusSource src = FocusSource::Explicit,
                 const std::source_location loc =
                     std::source_location::current()) {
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
    if (const EntityID group = nearest_focus_group(id); group != ROOT) {
      if (OptEntity opt = UICollectionHolder::getEntityForID(group);
          opt.valid()) {
        const EntityID tray = tray_parent_of(id);
        opt.asE().template get<FocusGroup>().last_focused =
            tray == ROOT ? id : tray;
      }
    }
  }

  [[nodiscard]] EntityHandle capture_focus() const {
    if (focus_id == ROOT)
      return EntityHandle::invalid();
    OptEntity e = UICollectionHolder::getEntityForID(focus_id);
    return e.has_value() ? UICollectionHolder::handle_for(e.asE())
                         : EntityHandle::invalid();
  }

  bool restore_focus(EntityHandle handle) {
    if (handle.is_invalid())
      return false;
    OptEntity e = UICollectionHolder::resolve(handle);
    if (!e.has_value())
      return false;
    Entity &target = e.asE();
    if (target.template is_missing<UIComponent>() ||
        target.template has_any<DoesNotTakeFocus, ShouldHide>())
      return false;
    set_focus(target.id, FocusSource::Restore);
    return true;
  }

  // --- Focus per scope (hanabi #335) ---------------------------------------
  //
  // with_focus_scope() already confines Tab (#336); this is the other half
  // a split view needs and cannot build on top: which widget in each pane
  // had the caret, and which pane the app says is active. Not plural
  // singletons -- one collection, one pointer, one focus_id, as before --
  // just a remembered handle per scope and a name for the active one.
  //
  // Handles, not ids, for scope and target alike: a pane closed and
  // another opened in its slot must not inherit a caret. Memory is written
  // at the end of a frame and on a switch, for every scope the focused
  // widget sits in, and never while an input gate is up, so a modal or a
  // dropdown inside a pane does not overwrite that pane's composer with
  // its own button.

  [[nodiscard]] EntityID active_focus_scope() const {
    OptEntity opt = UICollectionHolder::resolve(active_scope_handle);
    return opt.valid() && opt.asE().template has<FocusScope>() ? opt.asE().id
                                                                : ROOT;
  }

  /// What this scope would be given back, or ROOT. For an app that wants to
  /// draw the inactive pane's caret where it left it.
  [[nodiscard]] EntityID remembered_focus(EntityID scope) const {
    for (const auto &entry : focus_scope_memory) {
      OptEntity owner = UICollectionHolder::resolve(entry.scope);
      if (!owner.valid() || owner.asE().id != scope)
        continue;
      OptEntity target = UICollectionHolder::resolve(entry.focus);
      return target.valid() ? target.asE().id : ROOT;
    }
    return ROOT;
  }

  /// Name the active scope: the pane the keyboard belongs to. Call it on a
  /// switch, or every frame with the same id -- same scope is a no-op, so a
  /// click in the pane is never undone by the app agreeing with it
  /// afterwards. False when the id is not a live focus scope.
  ///
  /// The outgoing pane's focus is remembered and the incoming one's is
  /// restored at once when it can be, so text built later in this same
  /// pass already knows it has the caret. When it cannot -- the pane is
  /// being built for the first time, or its widget was hidden last frame --
  /// the restore is pending and HandleTabbing applies it after layout,
  /// falling back to the scope's first tab stop. Focus outside every scope
  /// (a modal, a menu) is left where it is and the switch lands when that
  /// focus comes back. ROOT clears the active scope and moves nothing.
  bool set_active_focus_scope(EntityID scope) {
    if (scope == ROOT) {
      remember_focus_scopes();
      active_scope_handle = EntityHandle::invalid();
      focus_scope_pending = false;
      return true;
    }
    OptEntity opt = UICollectionHolder::getEntityForID(scope);
    if (!opt.valid() || !opt.asE().template has<FocusScope>())
      return false;
    if (active_focus_scope() == scope)
      return true;
    remember_focus_scopes();
    active_scope_handle = UICollectionHolder::handle_for(opt.asE());
    focus_scope_pending = true;
    if (contains_in_subtree(scope, focus_id)) {
      // A click got here first. Keep what the person just pressed.
      remember_focus_scopes();
      focus_scope_pending = false;
      return true;
    }
    if (restore_remembered_focus(scope)) {
      focus_scope_pending = false;
      return true;
    }
    if (focus_id == ROOT || focus_id == FAKE ||
        nearest_focus_scope(focus_id) != ROOT) {
      // Nobody, or the pane being left: clear it, so the old composer does
      // not eat this frame's typing while the new pane is being built.
      set_focus(ROOT, FocusSource::Grab);
    }
    return true;
  }

  /// Drop a scope's memory, and its claim to be active. Closing a pane
  /// does this by itself when the entity goes; this is for a pane reused
  /// for something else.
  void forget_focus_scope(EntityID scope) {
    std::erase_if(focus_scope_memory, [&](const FocusScopeMemory &entry) {
      OptEntity owner = UICollectionHolder::resolve(entry.scope);
      return !owner.valid() || owner.asE().id == scope;
    });
    if (active_focus_scope() == scope) {
      active_scope_handle = EntityHandle::invalid();
      focus_scope_pending = false;
    }
  }

  // Write the current focus into every scope around it. EndUIContextManager
  // calls it each frame; a switch calls it before it moves anything.
  void remember_focus_scopes() {
    if (focus_id < 0 || !input_gates.empty())
      return;
    OptEntity focused = UICollectionHolder::getEntityForID(focus_id);
    if (!focused.valid())
      return;
    const EntityHandle focus = UICollectionHolder::handle_for(focused.asE());
    EntityID cur = focus_id;
    for (int depth = 0; depth < 64 && cur >= 0; ++depth) {
      OptEntity opt = UICollectionHolder::getEntityForID(cur);
      if (!opt.valid())
        return;
      Entity &e = opt.asE();
      if (e.template has<FocusScope>()) {
        const EntityHandle scope = UICollectionHolder::handle_for(e);
        auto it = std::find_if(focus_scope_memory.begin(),
                               focus_scope_memory.end(),
                               [&](const FocusScopeMemory &entry) {
                                 return entry.scope == scope;
                               });
        if (it == focus_scope_memory.end())
          focus_scope_memory.push_back({scope, focus});
        else
          it->focus = focus;
      }
      if (!e.template has<UIComponent>())
        return;
      cur = e.template get<UIComponent>().parent;
    }
  }

  // Scopes and targets that died, stopped being scopes, or were recycled.
  void prune_focus_scopes() {
    std::erase_if(focus_scope_memory, [](const FocusScopeMemory &entry) {
      OptEntity scope = UICollectionHolder::resolve(entry.scope);
      return !scope.valid() || !scope.asE().template has<FocusScope>() ||
             !UICollectionHolder::resolve(entry.focus).valid();
    });
    if (active_focus_scope() == ROOT) {
      active_scope_handle = EntityHandle::invalid();
      focus_scope_pending = false;
    }
  }

  // HandleTabbing, after the tab order is known. True when the active scope
  // has answered the initial-focus question, including by answering that
  // an empty pane gets nobody.
  bool apply_active_focus_scope() {
    prune_focus_scopes();
    const EntityID scope = active_focus_scope();
    if (scope == ROOT || !is_input_allowed(scope))
      return false; // no scope, or a modal over it: ordinary rules
    if (contains_in_subtree(scope, focus_id)) {
      // Unless it stopped being somewhere a caret can be: a switch restores
      // during the build, before the widget it restored is rebuilt hidden.
      OptEntity focused = UICollectionHolder::getEntityForID(focus_id);
      if (focused.valid() && focus_target_usable(focused.asE(), scope)) {
        focus_scope_pending = false;
        return true;
      }
      focus_scope_pending = true;
      set_focus(ROOT, FocusSource::Grab);
    }
    if (!focus_scope_pending) {
      if (focus_id != ROOT && focus_id != FAKE)
        return true; // a click elsewhere is not this system's to undo
      // Blurred. The ordinary grab, but in this pane and in tree order.
      for (EntityID id : focus_order)
        if (contains_in_subtree(scope, id)) {
          try_to_grab(id);
          break;
        }
      return true;
    }
    if (focus_id != ROOT && focus_id != FAKE &&
        nearest_focus_scope(focus_id) == ROOT)
      return true; // a modal or menu has it; the switch waits
    if (restore_remembered_focus(scope)) {
      focus_scope_pending = false;
      return true;
    }
    for (EntityID id : focus_order) {
      if (!contains_in_subtree(scope, id))
        continue;
      if (!grab_initial_focus && !pressed_forward_navigation())
        return true; // still pending: Tab is what starts this pane
      set_focus(id, grab_initial_focus ? FocusSource::Grab
                                       : FocusSource::Explicit);
      focus_scope_pending = false;
      return true;
    }
    set_focus(ROOT, FocusSource::Grab);
    return true; // empty this frame, and still pending for the frame it is not
  }

private:
  struct FocusScopeMemory {
    EntityHandle scope;
    EntityHandle focus;
  };
  std::vector<FocusScopeMemory> focus_scope_memory;
  EntityHandle active_scope_handle = EntityHandle::invalid();
  bool focus_scope_pending = false;

  [[nodiscard]] bool focus_target_usable(Entity &e, EntityID scope) const {
    if (e.template is_missing<UIComponent>() ||
        e.template has_any<DoesNotTakeFocus, ShouldHide>() ||
        is_disabled(e) || !e.template get<UIComponent>().was_rendered_to_screen ||
        e.template get<UIComponent>().should_hide ||
        !contains_in_subtree(scope, e.id) || !is_input_allowed(e.id))
      return false;
    EntityID cur = e.id;
    for (int depth = 0; depth < 64 && cur >= 0; ++depth) {
      OptEntity opt = UICollectionHolder::getEntityForID(cur);
      if (!opt.valid())
        return false;
      if (opt.asE().template has<Inert>())
        return false;
      if (!opt.asE().template has<UIComponent>())
        break;
      cur = opt.asE().template get<UIComponent>().parent;
    }
    return true;
  }

  bool restore_remembered_focus(EntityID scope) {
    const EntityID target = remembered_focus(scope);
    if (target == ROOT)
      return false;
    OptEntity opt = UICollectionHolder::getEntityForID(target);
    if (!opt.valid() || !focus_target_usable(opt.asE(), scope))
      return false;
    set_focus(target, FocusSource::Restore);
    return true;
  }

public:

  // :focus-visible: the ring exists for users who cannot see a pointer.
  [[nodiscard]] bool focus_visible() const {
    return focus_modality != FocusSource::Pointer;
  }

  // "Pointer at systems.h:331", for a diagnostic to print.
  [[nodiscard]] std::string focus_origin() const {
    const char *src = focus_source == FocusSource::Grab      ? "Grab"
                      : focus_source == FocusSource::Pointer ? "Pointer"
                      : focus_source == FocusSource::Restore ? "Restore"
                                                             : "Explicit";
    if (!focus_set_file)
      return std::string(src) + " (never set)";
    const std::string path = focus_set_file;
    const size_t slash = path.find_last_of('/');
    return std::format("{} at {}:{}", src,
                       slash == std::string::npos ? path
                                                  : path.substr(slash + 1),
                       focus_set_line);
  }

  // Walks UP: the tree is cleared each frame, so a caller asking before it has
  // re-added its children would see an empty subtree. Bounded to avoid a hang.
  [[nodiscard]] bool contains_in_subtree(EntityID ancestor,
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

  /// Mouse over this element or anything inside it. One global hot_id means a
  /// hoverable child otherwise steals its parent row's hover fill.
  [[nodiscard]] bool mouse_in_subtree(EntityID id) const {
    return contains_in_subtree(id, hot_id);
  }
  /// A secondary click finished over this element or anything inside it --
  /// what a context menu opens on. Pair it with `mouse.pos` for the anchor:
  ///
  ///   if (ctx.is_right_click(row.ent().id)) { at = ctx.mouse.pos; open = true; }
  ///
  /// Uses last frame's hot, like mouse_was_in_subtree, because a screen asks
  /// this while it is being rebuilt and hot_id is not resolved until after.
  ///
  /// The element or a descendant must be hit-testable -- carry a click or drag
  /// listener -- because that is what hot resolves against. Asking about a
  /// plain div is the obvious first thing to try and would otherwise never
  /// fire, so it says so rather than quietly answering no.
  [[nodiscard]] bool is_right_click(EntityID id) const {
    if (pointer_owned_externally || !mouse.right_just_released)
      return false;
    if (contains_in_subtree(id, prev_hot_id))
      return true;
    warn_if_not_hit_testable(id, "is_right_click");
    return false;
  }
  [[nodiscard]] bool is_middle_click(EntityID id) const {
    if (pointer_owned_externally || !mouse.middle_just_released)
      return false;
    if (contains_in_subtree(id, prev_hot_id))
      return true;
    warn_if_not_hit_testable(id, "is_middle_click");
    return false;
  }
  [[nodiscard]] bool is_double_click(EntityID id) const {
    if (!mouse.just_released || mouse.click_count != 2)
      return false;
    if (contains_in_subtree(id, prev_hot_id))
      return true;
    warn_if_not_hit_testable(id, "is_double_click");
    return false;
  }
  [[nodiscard]] bool is_triple_click(EntityID id) const {
    if (!mouse.just_released || mouse.click_count != 3)
      return false;
    if (contains_in_subtree(id, prev_hot_id))
      return true;
    warn_if_not_hit_testable(id, "is_triple_click");
    return false;
  }
  /// Previous frame's answer. Use this while building a screen: hot_id is not
  /// resolved until after.
  [[nodiscard]] bool mouse_was_in_subtree(EntityID id) const {
    return contains_in_subtree(id, prev_hot_id);
  }
  /// Does focus sit on this element or anything inside it?
  [[nodiscard]] bool focus_in_subtree(EntityID id) const {
    return contains_in_subtree(id, focus_id);
  }

  void active_if_mouse_inside(EntityID id, RectangleType rect) {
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

  void reset() {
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
    focus_scope_memory.clear();
    active_scope_handle = EntityHandle::invalid();
    focus_scope_pending = false;
    prev_focus_index = -1;
    render_cmds.clear();
    input_gates.clear();
    dismissal_layers.clear();
    dismissal_press_claimed = false;
    last_action = InputAction::None;
    last_action_modifiers = 0;
    all_actions.reset();
    all_actions_repeat.reset();
    value_problems.clear();
  }

  void try_to_grab(EntityID id) {
    focused_ids.insert(id);
    if (!has_focus(ROOT))
      return;
    // An active scope is where initial focus goes. Without this the
    // per-entity pass below would hand it to whichever pane the collection
    // happened to visit first. A scope behind a modal gate does not count:
    // the modal is what should be grabbed then.
    if (const EntityID scope = active_focus_scope();
        scope != ROOT && is_input_allowed(scope) &&
        !contains_in_subtree(scope, id))
      return;
    if (grab_initial_focus) {
      // Grab, not Explicit: this runs every frame for whichever widget happens
      // to be first, and Grab never sets the modality, so the automatic grab
      // does not light the focus ring or count as interaction.
      set_focus(id, FocusSource::Grab);
      return;
    }
    if (pressed_forward_navigation())
      set_focus(id, FocusSource::Explicit);
  }

  bool pressed_forward_navigation() {
    if constexpr (magic_enum::enum_contains<InputAction>("WidgetNext")) {
      if (pressed(InputAction::WidgetNext))
        return true;
    }
    if constexpr (magic_enum::enum_contains<InputAction>("WidgetDown")) {
      if (theme.arrows_tab && pressed(InputAction::WidgetDown))
        return true;
    }
    return false;
  }

  /// Once per element; otherwise a right-click there is a silent no-op.
  void warn_if_not_hit_testable(EntityID id, const char *query) const {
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

  [[nodiscard]] bool is_mouse_press(EntityID id) const {
    bool was_press =
        mouse.just_pressed && is_active(id) && is_hot(id) && !mouse.press_moved;
    return was_press;
  }

  [[nodiscard]] bool is_mouse_click(EntityID id) const {
    bool was_click = mouse.just_released && is_active(id) && is_hot(id) &&
                     !mouse.press_moved;
    // if(was_click){play_sound();}
    return was_click;
  }

  [[nodiscard]] bool mouse_activates(EntityID id) const {
    ClickActivationMode activation_mode = theme.click_activation_mode;
    if (OptEntity opt_ent = UICollectionHolder::getEntityForID(id);
        opt_ent.has_value() && opt_ent.asE().has<HasClickActivationMode>()) {
      activation_mode = opt_ent.asE().get<HasClickActivationMode>().mode;
    }
    return activation_mode == ClickActivationMode::Press ? is_mouse_press(id)
                                                         : is_mouse_click(id);
  }

  [[nodiscard]] bool pressed(const InputAction &name) {
    bool a = last_action == name;
    if (a) {
      // ui::sounds::select();
      last_action = InputAction::None;
    }
    return a;
  }

  [[nodiscard]] bool pressed_exact(const InputAction &name) {
    if (last_action != name) return false;
    if (input::get_current_modifiers() != last_action_modifiers) return false;
    last_action = InputAction::None;
    return true;
  }

  [[nodiscard]] bool pressed_or_repeat(const InputAction &name) {
    if (pressed(name)) return true;
    size_t idx = magic_enum::enum_index<InputAction>(name).value();
    bool a = all_actions_repeat[idx];
    if (a) all_actions_repeat[idx] = false;
    return a;
  }

  [[nodiscard]] bool is_held_down(const InputAction &name) {
    bool a = all_actions[magic_enum::enum_index<InputAction>(name).value()];
    if (a) {
      // ui::sounds::select();
      all_actions[magic_enum::enum_index<InputAction>(name).value()] = false;
    }
    return a;
  }

  bool dispatch_focused_shortcut(InputAction action) {
    if (action == InputAction::None)
      return false;
    const int wanted = static_cast<int>(action);
    EntityID cur = focus_id;
    for (int depth = 0; depth < 64 && cur != ROOT && cur >= 0; depth++) {
      OptEntity opt = UICollectionHolder::getEntityForID(cur);
      if (!opt.has_value())
        break;
      Entity &e = opt.asE();
      if (is_input_allowed(cur) && e.template has<HasShortcuts>() &&
          e.template get<HasShortcuts>().dispatch(wanted, e)) {
        last_action = InputAction::None;
        last_action_modifiers = 0;
        const auto idx = magic_enum::enum_index<InputAction>(action);
        if (idx.has_value()) {
          all_actions.reset(idx.value());
          all_actions_repeat.reset(idx.value());
        }
        return true;
      }
      if (!e.template has<UIComponent>())
        break;
      cur = e.template get<UIComponent>().parent;
    }
    return false;
  }

  [[nodiscard]] static constexpr bool has_value_action_pair() {
    return magic_enum::enum_contains<InputAction>("ValueUp") &&
           magic_enum::enum_contains<InputAction>("ValueDown");
  }

  [[nodiscard]] static bool
  value_bindings_collide(const input::AnyInput &a, const input::AnyInput &b) {
    if (a.index() != b.index())
      return false;
    if (const auto *chord = std::get_if<input::KeyChord>(&a)) {
      const auto &other = std::get<input::KeyChord>(b);
      // The same key with the same modifiers. A more specific chord is fine:
      // input collection suppresses the less specific match when it fires.
      return chord->key == other.key &&
             chord->required_modifiers == other.required_modifiers;
    }
    return a == b;
  }

  // Why ValueUp/ValueDown cannot run under this mapping, if they cannot.
  // Layered apps can ask this about a layer; the frame loop asks it about
  // the plain mapping when one is registered.
  [[nodiscard]] static std::vector<std::string> value_action_problems(
      const input::ProvidesInputMapping::GameMapping &mapping) {
    const bool up = magic_enum::enum_contains<InputAction>("ValueUp");
    const bool down = magic_enum::enum_contains<InputAction>("ValueDown");
    if (!up && !down)
      return {};
    if (!up || !down)
      return {std::format(
          "ValueUp and ValueDown come as a pair; the input enum declares "
          "only {}, so neither will adjust a value",
          up ? "ValueUp" : "ValueDown")};
    const auto bindings = [&mapping](std::string_view name) {
      const auto action = magic_enum::enum_cast<InputAction>(name);
      if (!action)
        return input::ValidInputs{};
      const auto found = mapping.find(static_cast<int>(*action));
      return found == mapping.end() ? input::ValidInputs{} : found->second;
    };
    std::vector<std::string> problems;
    const std::pair<std::string_view, std::string_view> pairs[] = {
        {"ValueUp", "WidgetUp"},     {"ValueUp", "WidgetDown"},
        {"ValueDown", "WidgetUp"},   {"ValueDown", "WidgetDown"},
        {"ValueUp", "ValueDown"},   {"ValueUp", "ScrollPageUp"},
        {"ValueUp", "ScrollPageDown"}, {"ValueDown", "ScrollPageUp"},
        {"ValueDown", "ScrollPageDown"},
    };
    for (const auto &[left, right] : pairs) {
      bool collides = false;
      for (const auto &a : bindings(left))
        for (const auto &b : bindings(right))
          collides = collides || value_bindings_collide(a, b);
      if (collides)
        problems.push_back(std::format(
            "{} and {} share an input binding; a single-slot action cannot "
            "mean both, so the value actions are refused "
            "until the bindings differ",
            left, right));
    }
    return problems;
  }

  void refresh_value_actions(
      const input::ProvidesInputMapping::GameMapping &mapping) {
    std::vector<std::string> problems = value_action_problems(mapping);
    if (problems == value_problems)
      return;
    value_problems = std::move(problems);
    for (const std::string &problem : value_problems)
      log_error("{}", problem);
  }

  [[nodiscard]] bool value_up_pressed() {
    return value_pressed("ValueUp");
  }
  [[nodiscard]] bool value_down_pressed() {
    return value_pressed("ValueDown");
  }

  [[nodiscard]] bool value_pressed(std::string_view name) {
    if (!has_value_action_pair() || !value_problems.empty())
      return false;
    const auto action = magic_enum::enum_cast<InputAction>(name);
    return action && pressed_or_repeat(*action);
  }

  // Does the focused element own WidgetUp/WidgetDown? When true they belong to
  // it and must not move focus.
  [[nodiscard]] bool focused_consumes_directional_input() const {
    if (focus_id == ROOT)
      return false;
    if (tray_parent_of(focus_id) != ROOT)
      return true;
    OptEntity opt = UICollectionHolder::getEntityForID(focus_id);
    return opt.valid() &&
           opt.asE().template has<ConsumesDirectionalInput>();
  }

  [[nodiscard]] bool is_focusable(const Entity &e, bool for_tab) const {
    if (!e.template has_any<HasClickListener, HasDragListener,
                            HasLeftRightListener, HasValueListener>())
      return false;
    if (e.template has_any<SkipWhenTabbing, DoesNotTakeFocus, ShouldHide>() ||
        is_disabled(e))
      return false;
    // Disabled keeps its click listener on purpose -- it is the shield that
    // stops a press reaching whatever is underneath -- but a shield is not
    // a Tab stop. Trays already skipped disabled children; Tab did not, so
    // keyboard users landed on controls that could not act.
    if (is_disabled(e))
      return false;
    EntityID cur_id = e.id;
    for (int depth = 0; depth < 64 && cur_id >= 0; ++depth) {
      OptEntity cur = UICollectionHolder::getEntityForID(cur_id);
      if (!cur.valid())
        break;
      if (cur.asE().template has<Inert>())
        return false;
      // Depth 1 is the parent: a tray is the Tab stop, its direct children
      // are not, and no public skip flag has to be borrowed to say so.
      if (for_tab && depth == 1 && cur.asE().template has<HasTray>())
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

  [[nodiscard]] bool is_tab_focusable(const Entity &e) const {
    return is_focusable(e, true);
  }

  [[nodiscard]] bool is_pointer_focusable(const Entity &e) const {
    return is_focusable(e, false);
  }

  [[nodiscard]] std::vector<EntityID> build_tab_order() const {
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

  [[nodiscard]] EntityID nearest_focus_scope(EntityID id) const {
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

  [[nodiscard]] std::vector<EntityID>
  tab_order_for(EntityID focused, const std::vector<EntityID> &order) const {
    const EntityID scope = nearest_focus_scope(focused);
    if (scope == ROOT)
      return order;
    std::vector<EntityID> scoped;
    for (EntityID id : order)
      if (nearest_focus_scope(id) == scope)
        scoped.push_back(id);
    return scoped;
  }

  void move_focus_in(const std::vector<EntityID> &ids, EntityID current,
                     int dir) {
    if (ids.empty())
      return;
    const auto it = std::find(ids.begin(), ids.end(), current);
    if (it == ids.end()) {
      set_focus(dir < 0 ? ids.back() : ids.front(), FocusSource::Explicit);
      return;
    }
    const long n = static_cast<long>(ids.size());
    const long idx = (static_cast<long>(it - ids.begin()) + dir) % n;
    set_focus(ids[static_cast<size_t>(idx < 0 ? idx + n : idx)],
              FocusSource::Explicit);
  }

  [[nodiscard]] EntityID current_tab_id(
      const std::vector<EntityID> &scoped) const {
    if (std::find(scoped.begin(), scoped.end(), focus_id) != scoped.end())
      return focus_id;
    const EntityID tray = tray_parent_of(focus_id);
    return tray == ROOT ? focus_id : tray;
  }

  // Tab. A focus group collapses to one stop at the place its first member
  // holds in tree order; a FocusScope still confines the whole walk first.
  void move_focus(int dir) {
    const std::vector<EntityID> order = build_tab_order();
    focus_order = order;
    const std::vector<EntityID> scoped = tab_order_for(focus_id, order);
    if (scoped.empty())
      return;
    struct Stop {
      EntityID group;
      std::vector<EntityID> members;
    };
    std::vector<Stop> stops;
    for (EntityID id : scoped) {
      const EntityID group = nearest_focus_group(id);
      auto stop =
          group == ROOT
              ? stops.end()
              : std::find_if(stops.begin(), stops.end(), [group](const Stop &x) {
                  return x.group == group;
                });
      if (stop == stops.end())
        stops.push_back(Stop{group, {id}});
      else
        stop->members.push_back(id);
    }
    const EntityID current = current_tab_id(scoped);
    size_t at = stops.size();
    for (size_t i = 0; i < stops.size(); ++i)
      if (std::find(stops[i].members.begin(), stops[i].members.end(),
                    current) != stops[i].members.end())
        at = i;
    size_t next = 0;
    if (at == stops.size()) {
      next = dir < 0 ? stops.size() - 1 : 0;
    } else {
      const long n = static_cast<long>(stops.size());
      const long idx = (static_cast<long>(at) + dir) % n;
      next = static_cast<size_t>(idx < 0 ? idx + n : idx);
    }
    const Stop &stop = stops[next];
    EntityID entry = stop.members.front();
    if (stop.group != ROOT) {
      OptEntity group = UICollectionHolder::getEntityForID(stop.group);
      if (group.valid()) {
        const EntityID remembered =
            group.asE().template get<FocusGroup>().last_focused;
        if (std::find(stop.members.begin(), stop.members.end(), remembered) !=
            stop.members.end())
          entry = remembered;
      }
    }
    set_focus(entry, FocusSource::Explicit);
  }

  // Arrows wrap inside the nearest group, as trays and Tab already wrap.
  // Outside a group they keep the old flat walk, so entering one from either
  // side lands on the end you came from.
  void move_focus_arrow(int dir) {
    const std::vector<EntityID> order = build_tab_order();
    focus_order = order;
    const std::vector<EntityID> scoped = tab_order_for(focus_id, order);
    const EntityID current = current_tab_id(scoped);
    const EntityID group = nearest_focus_group(current);
    if (group == ROOT ||
        std::find(scoped.begin(), scoped.end(), current) == scoped.end()) {
      move_focus_in(scoped, current, dir);
      return;
    }
    std::vector<EntityID> members;
    for (EntityID id : scoped)
      if (nearest_focus_group(id) == group)
        members.push_back(id);
    move_focus_in(members, current, dir);
  }

  void process_tabbing(EntityID id) {
    if (has_focus(id)) {
      // Arrow Up/Down move focus, EXCEPT when the focused element owns them
      // (a tray stepping its children, a spinbox adjusting a value) or the
      // app has taken them over wholesale.
      const bool arrows_navigate =
          theme.arrows_tab && !focused_consumes_directional_input();
      int tab_dir = 0;
      int arrow_dir = 0;
      if constexpr (magic_enum::enum_contains<InputAction>("WidgetNext")) {
        if (pressed(InputAction::WidgetNext))
          tab_dir = 1;
        if constexpr (magic_enum::enum_contains<InputAction>("WidgetDown")) {
          if (arrows_navigate && pressed(InputAction::WidgetDown))
            arrow_dir = 1;
        }
      }
      if constexpr (magic_enum::enum_contains<InputAction>("WidgetBack")) {
        if (pressed(InputAction::WidgetBack))
          tab_dir = -1;
        if constexpr (magic_enum::enum_contains<InputAction>("WidgetUp")) {
          if (arrows_navigate && pressed(InputAction::WidgetUp))
            arrow_dir = -1;
        }
      }
      if (arrow_dir != 0) {
        if (arrow_dir > 0) {
          if constexpr (magic_enum::enum_contains<InputAction>("WidgetMod")) {
            if (is_held_down(InputAction::WidgetMod))
              arrow_dir = -1;
          }
        }
        move_focus_arrow(arrow_dir);
      } else if (tab_dir > 0) {
        bool reverse = false;
        if constexpr (magic_enum::enum_contains<InputAction>("WidgetMod")) {
          reverse = is_held_down(InputAction::WidgetMod);
        }
        move_focus(reverse ? -1 : 1);
      } else if (tab_dir < 0) {
        move_focus(-1);
      }
    }
    last_processed = id;
  }
  std::vector<RenderInfo> render_cmds;

  void queue_render(RenderInfo &&info) { render_cmds.emplace_back(info); }
};

using DefaultUIContext = UIContext<DefaultAction>;

// Gives a subtree its own theme while in scope. Not a ComponentConfig field:
// children are built by later calls, so the theme must outlive one config.
template <typename InputAction> struct ThemeScopeT {
  UIContext<InputAction> &ctx_;
  Theme saved_ctx_;
  Theme saved_global_;

  ThemeScopeT(UIContext<InputAction> &ctx, const Theme &t)
      : ctx_(ctx), saved_ctx_(ctx.theme),
        saved_global_(imm::ThemeDefaults::get().theme) {
    ctx.theme = t;
    imm::ThemeDefaults::get().theme = t;
  }
  ~ThemeScopeT() {
    ctx_.theme = saved_ctx_;
    imm::ThemeDefaults::get().theme = saved_global_;
  }

  ThemeScopeT(const ThemeScopeT &) = delete;
  ThemeScopeT &operator=(const ThemeScopeT &) = delete;
};


namespace detail {

struct WorldTransform {
  RectangleType rect{};
  float rotation = 0.f;
  Vector2Type rot_center{0.f, 0.f};
  bool ancestor_rotated = false;
};

static inline Vector2Type rect_center_of(RectangleType r) {
  return {r.x + r.width * 0.5f, r.y + r.height * 0.5f};
}

static inline Vector2Type rotate_point_around(Vector2Type p, Vector2Type pivot,
                                              float deg) {
  if (deg == 0.f)
    return p;
  const float rad = deg * 3.14159265358979323846f / 180.f;
  const float c = std::cos(rad), s = std::sin(rad);
  const float dx = p.x - pivot.x, dy = p.y - pivot.y;
  return {pivot.x + dx * c - dy * s, pivot.y + dx * s + dy * c};
}

static inline void apply_ancestor_steps(const Entity &entity, RectangleType &rect,
                                        float *total_rotation,
                                        bool *ancestor_rotated) {
  if (!entity.has<UIComponent>())
    return;
  EntityID pid = entity.get<UIComponent>().parent;
  int guard = 0;
  while (pid >= 0 && guard < 64) {
    OptEntity opt_parent = UICollectionHolder::getEntityForID(pid);
    if (!opt_parent.valid())
      break;
    Entity &parent = opt_parent.asE();
    if (parent.has<HasScrollView>()) {
      const HasScrollView &sv = parent.get<HasScrollView>();
      if (!(sv.auto_overflow && !sv.needs_scroll_y() && !sv.needs_scroll_x())) {
        rect.x -= sv.scroll_offset.x;
        rect.y -= sv.scroll_offset.y;
      }
    }
    if (!parent.has<UIComponent>())
      break;
    if (parent.has<HasUIModifiers>()) {
      const HasUIModifiers &mods = parent.get<HasUIModifiers>();
      if (mods.scale != 1.f) {
        const RectangleType pr = parent.get<UIComponent>().rect();
        const float px = pr.x + pr.width * mods.origin_x;
        const float py = pr.y + pr.height * mods.origin_y;
        rect.x = px + (rect.x - px) * mods.scale;
        rect.y = py + (rect.y - py) * mods.scale;
        rect.width *= mods.scale;
        rect.height *= mods.scale;
      }
      rect.x += mods.translate_x;
      rect.y += mods.translate_y;
      if (mods.rotation != 0.f) {
        RectangleType parent_rect = parent.get<UIComponent>().rect();
        parent_rect = mods.apply_modifier(parent_rect);
        const Vector2Type pivot = mods.rotation_center(parent_rect);
        const Vector2Type c = rect_center_of(rect);
        const Vector2Type nc = rotate_point_around(c, pivot, mods.rotation);
        rect.x += nc.x - c.x;
        rect.y += nc.y - c.y;
        if (total_rotation)
          *total_rotation += mods.rotation;
        if (ancestor_rotated)
          *ancestor_rotated = true;
      }
    }
    pid = parent.get<UIComponent>().parent;
    ++guard;
  }
}

// Maps a rect from an entity's layout space to where its ancestors put it:
// each ancestor's scroll, then its scale about its origin, then its translate,
// then its rotation (rect centre rotated about the ancestor pivot), nearest
// ancestor first. The one source of truth for render and hit-test, so
// a child of a scaled or translated parent is clickable where it is drawn.
static inline RectangleType apply_ancestor_transform(const Entity &entity,
                                                     RectangleType rect) {
  apply_ancestor_steps(entity, rect, nullptr, nullptr);
  return rect;
}

// Composes own rotation plus every ancestor rotation into one exact
// (rect, rotation, rot_center): rotating rect about rot_center by rotation
// matches applying each rotation about its own pivot in turn, because
// Rot(P, a) on a rect equals shifting its centre to Rot(P, a)(centre) and
// then rotating about that new centre. Input rect must already have the
// entity's own scale/translate applied (apply_modifier), not its rotation.
static inline WorldTransform resolve_world_transform(const Entity &entity,
                                                     RectangleType rect) {
  WorldTransform out;
  float total = 0.f;
  if (entity.has<HasUIModifiers>()) {
    const HasUIModifiers &mods = entity.get<HasUIModifiers>();
    if (mods.rotation != 0.f) {
      const Vector2Type pivot = mods.rotation_center(rect);
      const Vector2Type c = rect_center_of(rect);
      const Vector2Type nc = rotate_point_around(c, pivot, mods.rotation);
      rect.x += nc.x - c.x;
      rect.y += nc.y - c.y;
      total = mods.rotation;
    }
  }
  bool ancestor_rotated = false;
  apply_ancestor_steps(entity, rect, &total, &ancestor_rotated);
  out.rect = rect;
  out.rotation = total;
  out.rot_center = rect_center_of(rect);
  out.ancestor_rotated = ancestor_rotated;
  return out;
}

} // namespace detail

} // namespace ui

} // namespace afterhours
