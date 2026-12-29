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
#include <map>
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

struct SemanticFocusIdentity {
  std::string scope;
  std::string region;
  std::string item;
  std::string control;
  bool operator==(const SemanticFocusIdentity &) const = default;
};

struct HasSemanticFocusIdentity : BaseComponent {
  SemanticFocusIdentity identity;
  bool region_fallback = false;
};

inline void bind_semantic_focus(Entity &entity,
                                SemanticFocusIdentity identity) {
  auto &bound = entity.addComponentIfMissing<HasSemanticFocusIdentity>();
  bound.identity = std::move(identity);
  bound.region_fallback = false;
}

inline void bind_semantic_focus_region(Entity &entity,
                                       SemanticFocusIdentity identity) {
  identity.item.clear();
  identity.control.clear();
  auto &bound = entity.addComponentIfMissing<HasSemanticFocusIdentity>();
  bound.identity = std::move(identity);
  bound.region_fallback = true;
  entity.addComponentIfMissing<HasClickListener>([](Entity &) {});
  if (entity.has<HasColor>())
    entity.get<HasColor>().skip_hover_override = true;
}

enum struct SemanticFocusResult { None, Pending, Exact, RegionFallback };

enum struct FocusReturnDismissal { Restore, OutsidePress };

struct SemanticFocusRequest {
  SemanticFocusIdentity identity;
  std::function<bool()> still_valid;
  FocusSource source = FocusSource::Explicit;
};

struct FocusReturnToken {
  EntityHandle handle = EntityHandle::invalid();
  std::optional<SemanticFocusIdentity> identity;
};

struct FocusReturnPoint {
  std::string overlay;
  std::optional<SemanticFocusRequest> request;
};
// Which order Tab (and a focus group's arrows) believe. Tree is the shipped
// default and the right answer for structured screens, where the source
// knows a sidebar is a column. Visual is for screens laid out by position
// -- absolute panels, canvases, a row built right to left -- where reading
// the tree would send the ring backwards across the screen.
enum struct TabOrderMode { Tree, Visual };

namespace detail {
// Defined below UIContext, with the rest of the transform walk. Visual tab
// order needs where an element is actually put, scroll and all.
static inline RectangleType apply_ancestor_transform(const Entity &entity,
                                                     RectangleType rect);
} // namespace detail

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

// Where the focus ring's transition has got to, for the one widget that has
// it. Renderers resolve the ring through a const context, so this is mutable
// there; last_frame keeps a second resolve in the same frame from advancing
// the transition twice.
struct FocusRingTransition {
  EntityID entity = -1;
  float appearance = 1.f;
  float hover = 0.f;
  long long last_frame = -1;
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
  // Tab stops, not every focusable: a focus group contributes the one member
  // Tab should land on, while focused_ids still holds every member.
  std::vector<EntityID> focus_order;
  // Last frame's candidates and stops, kept on purpose. BeginUIContextManager
  // clears focus_order every frame, so a control disabled under focus used
  // to evict to the front of the screen instead of to whoever followed it.
  std::vector<EntityID> previous_focus_candidates;
  std::vector<EntityID> previous_focus_order;
  TabOrderMode tab_order_mode = TabOrderMode::Tree;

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
  // A keyboard/gamepad-first screen knows its first control should wear the
  // ring on frame 1. This is that statement, rather than a game forcing
  // has_interacted and thereby claiming an interaction happened. It only
  // covers the pristine state: once input arrives, the ordinary
  // :focus-visible rules decide.
  bool show_initial_focus = false;
  std::optional<SemanticFocusRequest> pending_semantic_focus;
  EntityHandle pending_focus_restore = EntityHandle::invalid();
  std::vector<FocusReturnPoint> focus_return_stack;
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
  // Bumped by BeginUIContextManager. Animation state that a const render
  // pass advances uses it to move once per frame, however often it is asked.
  long long frame_index = 0;
  mutable FocusRingTransition focus_ring_transition;

  enum struct DismissalKind { App, Menu, Popover, Modal };
  struct DismissalLayer {
    EntityID owner = -1;
    EntityID panel = -1;
    DismissalKind kind = DismissalKind::App;
    // Where focus was when the layer first joined, when that was outside
    // it. Menus capture their own before focusing the panel, so theirs
    // stays invalid here; an app panel usually doesn't, and closing it
    // used to strand focus on a panel nobody builds any more.
    FocusReturnToken restore;
  };
  std::vector<DismissalLayer> dismissal_layers;
  // One click dismisses one layer, so the claim lives for the whole
  // gesture. Clearing it every frame let the backdrop release close the
  // modal that the press had already spent itself above.
  bool dismissal_press_claimed = false;

  void begin_dismissal_frame() {
    if (mouse.just_pressed)
      dismissal_press_claimed = false;
  }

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
    const bool focus_outside =
        focus_id != ROOT && !contains_in_subtree(panel, focus_id) &&
        !contains_in_subtree(owner, focus_id);
    dismissal_layers.push_back({owner, panel, kind,
                                focus_outside ? capture_focus_return()
                                              : FocusReturnToken{}});
  }

  void remove_dismissal_layer(EntityID owner) {
    std::optional<DismissalLayer> gone;
    std::erase_if(dismissal_layers, [&](const DismissalLayer &layer) {
      if (layer.owner != owner)
        return false;
      gone = layer;
      return true;
    });
    // Give focus back before whatever is underneath asks about it. A menu
    // that finds focus outside itself closes on focus loss, which is how
    // one outside click used to take a picker, the menu under it, and
    // then the dialog.
    if (gone && !pending_semantic_focus &&
        pending_focus_restore.is_invalid() &&
        contains_in_subtree(gone->panel, focus_id) &&
        !restore_focus(gone->restore.handle))
      restore_focus(gone->restore);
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
    if (!mouse.just_pressed)
      return false;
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

  bool has_focus(EntityID id) const {
    return focus_id == id ||
           (id >= 0 && focus_id >= 0 && focus_id == resolve_focus_target(id));
  }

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
    return id != ROOT &&
           (visual_focus_id == id || visual_focus_id == resolve_focus_target(id));
  }
  // Records WHERE focus was set, not just that it was. A screen whose Tab
  // order breaks has to find the last writer, and nothing reported it: the
  // search was guess-and-rebuild. File and line rather than a built string,
  // so this stays free enough to leave on.
  EntityID resolve_focus_target(EntityID id) const {
    for (int depth = 0; depth < 8 && id >= 0; ++depth) {
      OptEntity e = UICollectionHolder::getEntityForID(id);
      if (!e.has_value() || !e.asE().has<FocusProxy>())
        return id;
      const EntityID target = e.asE().get<FocusProxy>().target;
      if (target == id)
        return id;
      id = target;
    }
    return id;
  }

  // The tray this control is a stop of, or ROOT. Direct children always;
  // deeper stops only where the tray asked for descendants, and only
  // through containers that are not themselves clickable -- the same walk
  // HandleTrayNavigation collects with, so a wrapped segmented control's
  // segments belong to it and a button inside a clickable row does not.
  // Nothing is stamped on the child: a stamp landed a frame after Tab had
  // already offered every child, and outlived the tray that put it there.
  [[nodiscard]] EntityID tray_parent_of(EntityID id) const {
    EntityID cur = id;
    for (int depth = 0; depth < 64 && cur >= 0; ++depth) {
      OptEntity opt = UICollectionHolder::getEntityForID(cur);
      if (!opt.valid() || !opt.asE().template has<UIComponent>())
        return ROOT;
      const EntityID parent = opt.asE().template get<UIComponent>().parent;
      if (parent < 0)
        return ROOT;
      OptEntity parent_opt = UICollectionHolder::getEntityForID(parent);
      if (!parent_opt.valid())
        return ROOT;
      Entity &p = parent_opt.asE();
      if (p.template has<HasTray>())
        return depth == 0 || p.template get<HasTray>().navigable_descendants
                   ? parent
                   : ROOT;
      if (p.template has<HasClickListener>())
        return ROOT;
      cur = parent;
    }
    return ROOT;
  }

  void set_focus(EntityID id, FocusSource src = FocusSource::Explicit,
                 const std::source_location loc =
                     std::source_location::current()) {
    id = resolve_focus_target(id);
    if (src != FocusSource::Grab) {
      pending_semantic_focus.reset();
      pending_focus_restore = EntityHandle::invalid();
    }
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
    // Every route in -- Tab, arrows, a click, hover-follow, an app restoring
    // focus -- goes through here, so this is the
    // one place a group's remembered member has to learn about it.
    remember_focus_group_member(id);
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
    // A closing overlay often built its trigger disabled for that last
    // frame. Keep the handle until the next build makes it reachable,
    // rather than letting frame-end cleanup replace it with the front.
    if (is_disabled(target) || !is_input_allowed(target.id)) {
      pending_focus_restore = handle;
      return true;
    }
    set_focus(target.id, FocusSource::Restore);
    return true;
  }

  struct SemanticFocusMatch {
    SemanticFocusIdentity identity;
    EntityID bound_id = -1;
    bool region_fallback = false;
  };

  [[nodiscard]] std::optional<SemanticFocusMatch>
  semantic_focus_match(EntityID id) const {
    std::string control;
    bool proxy_control = false;
    EntityID cur = id;
    for (int depth = 0; depth < 64 && cur >= 0; ++depth) {
      OptEntity opt = UICollectionHolder::getEntityForID(cur);
      if (!opt.has_value())
        return std::nullopt;
      Entity &entity = opt.asE();
      std::string debug_name;
      if (entity.has<UIComponentDebug>() &&
          entity.get<UIComponentDebug>().type !=
              UIComponentDebug::Type::unknown)
        debug_name = entity.get<UIComponentDebug>().name();
      if (control.empty())
        control = debug_name;
      if (entity.has<FocusProxy>() && !proxy_control && !debug_name.empty()) {
        control = debug_name;
        proxy_control = true;
      }
      if (entity.has<HasSemanticFocusIdentity>()) {
        const auto &bound = entity.get<HasSemanticFocusIdentity>();
        SemanticFocusIdentity identity = bound.identity;
        if (identity.control.empty())
          identity.control = control;
        return SemanticFocusMatch{std::move(identity), entity.id,
                                  bound.region_fallback};
      }
      if (!entity.has<UIComponent>())
        return std::nullopt;
      const EntityID parent = entity.get<UIComponent>().parent;
      if (parent == cur)
        return std::nullopt;
      cur = parent;
    }
    return std::nullopt;
  }

  [[nodiscard]] std::optional<SemanticFocusIdentity>
  semantic_focus_identity(EntityID id) const {
    const auto match = semantic_focus_match(id);
    return match ? std::optional{match->identity} : std::nullopt;
  }

  [[nodiscard]] std::optional<SemanticFocusIdentity>
  capture_semantic_focus() const {
    return focus_id == ROOT ? std::nullopt
                            : semantic_focus_identity(focus_id);
  }

  void request_semantic_focus(SemanticFocusIdentity identity,
                              std::function<bool()> still_valid = {}) {
    pending_semantic_focus =
        SemanticFocusRequest{std::move(identity), std::move(still_valid)};
  }

  void cancel_semantic_focus() { pending_semantic_focus.reset(); }

  [[nodiscard]] bool has_pending_semantic_focus() const {
    return pending_semantic_focus.has_value();
  }

  [[nodiscard]] bool is_semantic_focus_eligible(const Entity &entity) const {
    if (entity.hasTag(UITag::DrawOnly) || is_disabled(entity) ||
        entity.is_missing<UIComponent>())
      return false;
    const UIComponent &component = entity.get<UIComponent>();
    if (component.should_hide || component.width() <= 0.f ||
        component.height() <= 0.f)
      return false;
    EntityID cur = entity.id;
    for (int depth = 0; depth < 64 && cur >= 0; ++depth) {
      OptEntity opt = UICollectionHolder::getEntityForID(cur);
      if (!opt.has_value())
        return false;
      Entity &ancestor = opt.asE();
      if (ancestor.has_any<Inert, ShouldHide>() ||
          (ancestor.has<UIComponent>() &&
           ancestor.get<UIComponent>().should_hide))
        return false;
      if (!ancestor.has<UIComponent>())
        break;
      const EntityID parent = ancestor.get<UIComponent>().parent;
      if (parent == cur)
        break;
      cur = parent;
    }
    // Pointer form: an exact identity may name a tray stop. The input
    // gate is asked separately in resolve, so a gated control defers.
    return focusable_without_gates(entity, false);
  }

  bool resolve_pending_focus_restore() {
    if (pending_focus_restore.is_invalid())
      return false;
    OptEntity e = UICollectionHolder::resolve(pending_focus_restore);
    if (!e.has_value()) {
      pending_focus_restore = EntityHandle::invalid();
      return false;
    }
    Entity &target = e.asE();
    if (target.template is_missing<UIComponent>() ||
        target.template has_any<DoesNotTakeFocus, ShouldHide>()) {
      pending_focus_restore = EntityHandle::invalid();
      return false;
    }
    if (is_disabled(target) || !is_input_allowed(target.id))
      return false;
    pending_focus_restore = EntityHandle::invalid();
    focused_ids.insert(target.id);
    set_focus(target.id, FocusSource::Restore);
    return true;
  }

  SemanticFocusResult resolve_semantic_focus() {
    if (!pending_semantic_focus)
      return SemanticFocusResult::None;
    if (pending_semantic_focus->still_valid &&
        !pending_semantic_focus->still_valid()) {
      pending_semantic_focus.reset();
      return SemanticFocusResult::None;
    }

    std::vector<EntityID> exact_bound;
    std::vector<EntityID> exact_descendant;
    std::vector<EntityID> fallback;
    for (const auto &entity :
         UICollectionHolder::get().collection.get_entities()) {
      if (!entity || !entity->has<UIComponent>() ||
          entity->hasTag(UITag::DrawOnly) || is_disabled(*entity))
        continue;
      const auto match = semantic_focus_match(entity->id);
      if (!match)
        continue;
      const bool exact =
          match->identity == pending_semantic_focus->identity;
      const bool region =
          match->region_fallback && match->bound_id == entity->id &&
          match->identity.scope == pending_semantic_focus->identity.scope &&
          match->identity.region == pending_semantic_focus->identity.region;
      if (!exact && !region)
        continue;
      const EntityID concrete = resolve_focus_target(entity->id);
      OptEntity target = UICollectionHolder::getEntityForID(concrete);
      if (!target.has_value() || !is_semantic_focus_eligible(target.asE()))
        continue;
      if (exact)
        (match->bound_id == entity->id ? exact_bound : exact_descendant)
            .push_back(entity->id);
      if (region)
        fallback.push_back(entity->id);
    }

    const bool has_exact = !exact_bound.empty() || !exact_descendant.empty();
    const std::vector<EntityID> *groups[] = {&exact_bound, &exact_descendant,
                                              &fallback};
    for (size_t group = 0; group < 3; ++group) {
      if (group == 2 && has_exact)
        break;
      for (EntityID id : *groups[group]) {
        const EntityID concrete = resolve_focus_target(id);
        if (!is_input_allowed(id) || !is_input_allowed(concrete))
          continue;
        const FocusSource source = pending_semantic_focus->source;
        pending_semantic_focus.reset();
        focused_ids.insert(concrete);
        set_focus(id, source);
        return group == 2 ? SemanticFocusResult::RegionFallback
                          : SemanticFocusResult::Exact;
      }
    }
    return SemanticFocusResult::Pending;
  }

  [[nodiscard]] FocusReturnToken capture_focus_return() const {
    return {capture_focus(), capture_semantic_focus()};
  }

  bool restore_focus(const FocusReturnToken &token,
                     std::function<bool()> still_valid = {}) {
    if (token.identity) {
      request_semantic_focus(*token.identity, std::move(still_valid));
      pending_semantic_focus->source = FocusSource::Restore;
      return true;
    }
    return restore_focus(token.handle);
  }

  void push_focus_return(std::string overlay,
                         std::function<bool()> still_valid = {}) {
    if (std::any_of(focus_return_stack.begin(), focus_return_stack.end(),
                    [&](const FocusReturnPoint &point) {
                      return point.overlay == overlay;
                    }))
      return;
    std::optional<SemanticFocusRequest> request;
    if (pending_semantic_focus) {
      request = std::move(pending_semantic_focus);
      pending_semantic_focus.reset();
    } else if (auto identity = capture_semantic_focus()) {
      request = SemanticFocusRequest{std::move(*identity),
                                     std::move(still_valid),
                                     FocusSource::Restore};
    }
    focus_return_stack.push_back(
        FocusReturnPoint{std::move(overlay), std::move(request)});
  }

  bool pop_focus_return(
      std::string_view overlay,
      FocusReturnDismissal dismissal = FocusReturnDismissal::Restore) {
    const auto it = std::find_if(
        focus_return_stack.begin(), focus_return_stack.end(),
        [&](const FocusReturnPoint &point) {
          return point.overlay == overlay;
        });
    if (it == focus_return_stack.end())
      return false;
    const bool top = std::next(it) == focus_return_stack.end();
    FocusReturnPoint point = std::move(*it);
    focus_return_stack.erase(it);
    if (top && dismissal == FocusReturnDismissal::Restore && point.request)
      pending_semantic_focus = std::move(point.request);
    return true;
  }

  [[nodiscard]] size_t focus_return_depth() const {
    return focus_return_stack.size();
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
  [[nodiscard]] bool focus_in_subtree(std::string_view name) const {
    const EntityID id = entity_by_debug_name(name);
    return id != ROOT && focus_in_subtree(id);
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
    previous_focus_candidates.clear();
    previous_focus_order.clear();
    focus_scope_memory.clear();
    active_scope_handle = EntityHandle::invalid();
    focus_scope_pending = false;
    prev_focus_index = -1;
    // Group memory is focus state, so pristine means it goes too. The mode
    // stays: like grab_initial_focus and the theme, it is how the app asked
    // this context to behave, not something a session accumulated.
    for (const auto &e : UICollectionHolder::get().collection.get_entities())
      if (e && e->template has<HasFocusGroup>())
        e->template get<HasFocusGroup>().remembered = EntityHandle::invalid();
    render_cmds.clear();
    input_gates.clear();
    pending_semantic_focus.reset();
    pending_focus_restore = EntityHandle::invalid();
    focus_return_stack.clear();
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
    // With hysteresis on, leaving and coming back is the whole point, so a
    // sticky press_moved cannot veto a release that resolution already
    // judged inside. A draggable ancestor still claims real drags first.
    bool was_click = mouse.just_released && is_active(id) && is_hot(id) &&
                     (!mouse.press_moved ||
                      theme.click_hysteresis_px.has_value());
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

private:
  // The control the keyboard thinks this is. A clicked segment isn't a
  // member of anything; the segmented control around it is, and that's what
  // a group should remember and what Tab should move relative to.
  [[nodiscard]] EntityID effective_focus(EntityID id) const {
    const EntityID tray = tray_parent_of(id);
    return tray == ROOT ? id : tray;
  }

  // Every control the keyboard may land on, before groups collapse to one
  // stop each. Group members stay in here individually: they are clicked,
  // hovered and arrowed to as real controls, and only the Tab list treats
  // them as one stop.
  [[nodiscard]] std::vector<EntityID> focus_candidates() const {
    std::vector<EntityID> candidates;
    std::set<EntityID> visited;
    const auto take = [&](Entity &entity) {
      if (!is_tab_focusable(entity))
        return;
      candidates.push_back(entity.id);
    };
    const auto visit = [&](auto &&self, Entity &entity) -> void {
      if (!visited.insert(entity.id).second)
        return;
      take(entity);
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
      if (e && !visited.contains(e->id))
        take(*e);
    }
    return tab_order_mode == TabOrderMode::Visual
               ? visual_focus_order(std::move(candidates))
               : candidates;
  }

  // Reading rows: controls whose boxes overlap vertically by at least half
  // the shorter box are one row and go left to right, and rows go top to
  // bottom. A plain sort on the top edge is not enough, since a control four
  // pixels lower than its neighbour would still belong after it, and the
  // row's anchor shrinks to its shortest member so a tall card cannot
  // bridge the rows beside it into one. This is left-to-right reading order
  // and nothing cleverer; a screen whose columns matter wants the tree.
  [[nodiscard]] std::vector<EntityID>
  visual_focus_order(std::vector<EntityID> candidates) const {
    struct Placed {
      EntityID id;
      RectangleType rect;
    };
    std::vector<Placed> placed;
    placed.reserve(candidates.size());
    for (std::size_t i = 0; i < candidates.size(); ++i) {
      OptEntity opt = UICollectionHolder::getEntityForID(candidates[i]);
      RectangleType rect{};
      if (opt.valid() && opt.asE().template has<UIComponent>()) {
        const Entity &e = opt.asE();
        rect = e.template get<UIComponent>().rect();
        if (e.template has<HasUIModifiers>())
          rect = e.template get<HasUIModifiers>().apply_modifier(rect);
        rect = detail::apply_ancestor_transform(e, rect);
      }
      // A rotated control keeps the box its centre moved to. Tab order is
      // not worth an axis-aligned hull, and pretending otherwise would
      // only make the answer harder to predict from the layout.
      placed.push_back({candidates[i], rect});
    }
    std::stable_sort(placed.begin(), placed.end(),
                     [](const Placed &a, const Placed &b) {
                       if (a.rect.y != b.rect.y)
                         return a.rect.y < b.rect.y;
                       if (a.rect.height != b.rect.height)
                         return a.rect.height < b.rect.height;
                       return a.rect.x < b.rect.x;
                     });

    const auto same_row = [](const RectangleType &anchor,
                             const RectangleType &rect) {
      const float shorter = std::min(anchor.height, rect.height);
      if (shorter <= 0.f) {
        const float centre = rect.y + rect.height * 0.5f;
        return centre >= anchor.y && centre <= anchor.y + anchor.height;
      }
      const float overlap =
          std::min(anchor.y + anchor.height, rect.y + rect.height) -
          std::max(anchor.y, rect.y);
      return overlap >= shorter * 0.5f;
    };

    std::vector<std::vector<Placed>> rows;
    RectangleType anchor{};
    for (const Placed &item : placed) {
      if (rows.empty() || !same_row(anchor, item.rect)) {
        rows.push_back({item});
        anchor = item.rect;
        continue;
      }
      rows.back().push_back(item);
      if (item.rect.height > 0.f && item.rect.height < anchor.height)
        anchor = item.rect;
    }

    std::vector<EntityID> order;
    order.reserve(candidates.size());
    for (auto &row : rows) {
      std::stable_sort(row.begin(), row.end(),
                       [](const Placed &a, const Placed &b) {
                         if (a.rect.x != b.rect.x)
                           return a.rect.x < b.rect.x;
                         return a.rect.y < b.rect.y;
                       });
      for (const Placed &item : row)
        order.push_back(item.id);
    }
    return order;
  }

  // Which member Tab lands on. The focused one wins, so focus assigned
  // directly cannot leave the stop naming somebody else; then the
  // remembered handle, if it's still a member this frame; then the first.
  [[nodiscard]] EntityID
  focus_group_stop(EntityID group,
                   const std::vector<EntityID> &members) const {
    if (members.empty())
      return ROOT;
    if (std::find(members.begin(), members.end(), focus_id) != members.end())
      return focus_id;
    OptEntity owner = UICollectionHolder::getEntityForID(group);
    if (owner.valid() && owner.asE().template has<HasFocusGroup>()) {
      const EntityHandle remembered =
          owner.asE().template get<HasFocusGroup>().remembered;
      if (remembered.is_valid()) {
        OptEntity member = UICollectionHolder::resolve(remembered);
        if (member.valid() &&
            std::find(members.begin(), members.end(), member.asE().id) !=
                members.end())
          return member.asE().id;
      }
    }
    return members.front();
  }

  void remember_focus_group_member(EntityID id) {
    id = effective_focus(id);
    const EntityID group = nearest_focus_group(id);
    if (group == ROOT)
      return;
    OptEntity owner = UICollectionHolder::getEntityForID(group);
    OptEntity member = UICollectionHolder::getEntityForID(id);
    if (owner.valid() && member.valid() &&
        owner.asE().template has<HasFocusGroup>())
      owner.asE().template get<HasFocusGroup>().remembered =
          UICollectionHolder::handle_for(member.asE());
  }

  // The press and its repeat, both spent. pressed_or_repeat leaves the
  // repeat bit up when the press answered first, and HandleTabbing goes on
  // to visit the control focus just moved to, so a held arrow would step
  // twice in one frame.
  [[nodiscard]] bool navigation_action_pending(InputAction action) const {
    if (last_action == action)
      return true;
    const auto idx = magic_enum::enum_index<InputAction>(action);
    return idx.has_value() && all_actions_repeat[idx.value()];
  }

  bool consume_navigation_action(InputAction action) {
    const bool once = pressed(action);
    bool repeat = false;
    if (const auto idx = magic_enum::enum_index<InputAction>(action);
        idx.has_value()) {
      repeat = all_actions_repeat[idx.value()];
      all_actions_repeat.reset(idx.value());
    }
    return once || repeat;
  }

  // Arrows along the group's flex direction, wrapping the way a tray wraps.
  // False when the group has no claim on the key, which is also when the key
  // hasn't been touched: a member that owns its arrows -- a slider in a
  // row, a text field, a segmented control -- still needs to find the
  // action there when its own system runs.
  bool process_focus_group_arrows() {
    const EntityID group = nearest_focus_group(focus_id);
    if (group == ROOT)
      return false;
    OptEntity owner = UICollectionHolder::getEntityForID(group);
    OptEntity focused = UICollectionHolder::getEntityForID(focus_id);
    if (!owner.valid() || !focused.valid() ||
        owner.asE().template is_missing<UIComponent>())
      return false;
    if (focused.asE().template has<ConsumesDirectionalInput>() ||
        tray_parent_of(focus_id) != ROOT)
      return false; // a tray stop's arrows belong to the tray
    const UIComponent &cmp = owner.asE().template get<UIComponent>();
    const bool horizontal = cmp.flex_direction == FlexDirection::Row;
    if (horizontal && focused.asE().template has<HasLeftRightListener>())
      return false;
    // This runs every frame focus sits in a group, and the candidate walk
    // below is a whole tree. No arrow on this axis, no walk.
    bool pending = false;
    if (horizontal) {
      if constexpr (magic_enum::enum_contains<InputAction>("WidgetLeft"))
        pending = pending || navigation_action_pending(InputAction::WidgetLeft);
      if constexpr (magic_enum::enum_contains<InputAction>("WidgetRight"))
        pending = pending || navigation_action_pending(InputAction::WidgetRight);
    } else {
      if constexpr (magic_enum::enum_contains<InputAction>("WidgetUp"))
        pending = pending || navigation_action_pending(InputAction::WidgetUp);
      if constexpr (magic_enum::enum_contains<InputAction>("WidgetDown"))
        pending = pending || navigation_action_pending(InputAction::WidgetDown);
    }
    if (!pending)
      return false;

    // One group can hold a scope, and arrows are not a way out of one.
    // The sequence is the members who share the focused control's nearest
    // scope, which is the same slice of the group Tab sees as one stop.
    const EntityID scope = nearest_focus_scope(focus_id);
    std::vector<EntityID> members;
    for (EntityID id : focus_candidates())
      if (nearest_focus_group(id) == group &&
          nearest_focus_scope(id) == scope)
        members.push_back(id);
    if (members.empty())
      return false;

    int dir = 0;
    if (horizontal) {
      if constexpr (magic_enum::enum_contains<InputAction>("WidgetLeft")) {
        if (consume_navigation_action(InputAction::WidgetLeft))
          dir = -1;
      }
      if constexpr (magic_enum::enum_contains<InputAction>("WidgetRight")) {
        if (dir == 0 && consume_navigation_action(InputAction::WidgetRight))
          dir = 1;
      }
      // A mirrored row put its first child on the right, so Right in tree
      // order is the previous member. Visual order already reads the
      // screen left to right and needs no correction.
      if (cmp.flex_row_reversed && tab_order_mode == TabOrderMode::Tree)
        dir = -dir;
    } else {
      if constexpr (magic_enum::enum_contains<InputAction>("WidgetUp")) {
        if (consume_navigation_action(InputAction::WidgetUp))
          dir = -1;
      }
      if constexpr (magic_enum::enum_contains<InputAction>("WidgetDown")) {
        if (dir == 0 && consume_navigation_action(InputAction::WidgetDown))
          dir = 1;
      }
    }
    if (dir == 0)
      return false;

    const auto it = std::find(members.begin(), members.end(), focus_id);
    if (it == members.end()) {
      // Focus is parked on a member that stopped being one -- disabled or
      // skip-tabbing since it was focused. Repair to the stop rather than
      // step from a position the keyboard can no longer reach.
      set_focus(focus_group_stop(group, members), FocusSource::Explicit);
    } else {
      const long n = static_cast<long>(members.size());
      const long idx = (static_cast<long>(it - members.begin()) + dir) % n;
      set_focus(members[static_cast<std::size_t>(idx < 0 ? idx + n : idx)],
                FocusSource::Explicit);
    }
    // The stop just became somebody else, and the frame-end fallback reads
    // the focused control's slot out of this list.
    focus_order = build_tab_order();
    return true;
  }

  [[nodiscard]] std::vector<EntityID>
  build_tab_order_from(const std::vector<EntityID> &candidates) const {
    // A group is one stop per scope it touches. Keying on the group alone
    // would leave the members outside an inner scope unreachable whenever
    // the remembered one happened to sit inside it.
    using Slice = std::pair<EntityID, EntityID>;
    std::map<Slice, std::vector<EntityID>> slices;
    for (EntityID id : candidates)
      if (const EntityID group = nearest_focus_group(id); group != ROOT)
        slices[{group, nearest_focus_scope(id)}].push_back(id);

    std::vector<EntityID> order;
    std::set<Slice> placed;
    for (EntityID id : candidates) {
      const EntityID group = nearest_focus_group(id);
      if (group == ROOT) {
        order.push_back(id);
        continue;
      }
      const Slice slice{group, nearest_focus_scope(id)};
      if (!placed.insert(slice).second)
        continue;
      // The stop sits where the group's first member sits, not where the
      // remembered one does. Otherwise leaving a toolbar from its last
      // button would move the whole toolbar later in the order, and
      // Shift+Tab back would land somewhere the user never left.
      order.push_back(focus_group_stop(group, slices[slice]));
    }
    return order;
  }

  // Who followed the anchor last frame and can still take focus, wrapping.
  [[nodiscard]] EntityID
  next_after(const std::vector<EntityID> &previous, EntityID anchor,
             const std::vector<EntityID> &want) const {
    const auto was = std::find(previous.begin(), previous.end(), anchor);
    if (was == previous.end())
      return ROOT;
    for (std::size_t step = 1; step <= previous.size(); ++step) {
      const EntityID cand = previous[
          (static_cast<std::size_t>(was - previous.begin()) + step) %
          previous.size()];
      if (std::find(want.begin(), want.end(), cand) != want.end())
        return cand;
    }
    return ROOT;
  }

  // A control disabled while it held focus would keep it forever: nobody
  // asks an ineligible control about Tab in the ordinary pass. Hand focus
  // to whoever followed it. A tray stop goes to its tray, a group member
  // stays in its group while anyone there can take it, and a scope never
  // spills focus outside itself -- dropping it beats escaping a modal pane.
  void evict_disabled_focus(const std::vector<EntityID> &candidates) {
    OptEntity focused = UICollectionHolder::getEntityForID(focus_id);
    if (!focused.valid() || !is_disabled(focused.asE()))
      return;
    const std::vector<EntityID> scoped = tab_order_for(focus_id, focus_order);
    const EntityID tray = tray_parent_of(focus_id);
    const EntityID anchor = tray == ROOT ? focus_id : tray;
    const auto was_candidate = [&](EntityID id) {
      return std::find(previous_focus_candidates.begin(),
                       previous_focus_candidates.end(), id) !=
                 previous_focus_candidates.end() ||
             std::find(previous_focus_order.begin(),
                       previous_focus_order.end(), id) !=
                 previous_focus_order.end();
    };
    if (!was_candidate(focus_id) && !was_candidate(anchor)) {
      // It never legitimately held focus, so there is no neighbour to
      // hand it to. FAKE keeps the ordinary grab from arming the front
      // control for the Enter that follows.
      set_focus(FAKE, FocusSource::Explicit);
      return;
    }
    EntityID next = ROOT;
    if (tray != ROOT &&
        std::find(candidates.begin(), candidates.end(), tray) !=
            candidates.end())
      next = tray;
    if (next == ROOT) {
      OptEntity a = UICollectionHolder::getEntityForID(anchor);
      if (a.valid() && a.asE().template has<HasFocusGroup>())
        next = tab_stop_for(anchor, scoped);
    }
    if (next == ROOT) {
      const EntityID group = nearest_focus_group(anchor);
      if (group != ROOT) {
        const EntityID scope = nearest_focus_scope(anchor);
        std::vector<EntityID> members;
        for (EntityID id : candidates)
          if (nearest_focus_group(id) == group &&
              nearest_focus_scope(id) == scope)
            members.push_back(id);
        next = next_after(previous_focus_candidates, anchor, members);
        if (next == ROOT && !members.empty())
          next = members.front();
      }
    }
    if (next == ROOT && !scoped.empty()) {
      EntityID order_anchor = anchor;
      if (std::find(previous_focus_order.begin(),
                    previous_focus_order.end(), anchor) ==
          previous_focus_order.end())
        if (const EntityID stop = tab_stop_for(anchor, previous_focus_order);
            stop != ROOT)
          order_anchor = stop;
      next = next_after(previous_focus_order, order_anchor, scoped);
      if (next == ROOT)
        next = scoped.front();
    }
    set_focus(next, FocusSource::Explicit);
    if (next != ROOT)
      focus_order = build_tab_order_from(candidates);
  }

public:
  // One eligibility check, asked two ways. The Tab form refuses a tray's
  // stops and a focus group's root; the pointer form reaches both, because
  // hovering a tray item focuses that item and clicking a toolbar's frame
  // lands on its stop at the frame end. Disabled, skip-tabbing and the
  // manual SkipWhenTabbing refuse both: a locked row means unreachable.
  [[nodiscard]] bool focusable_without_gates(const Entity &e, bool for_tab) const {
    if (!e.template has_any<HasClickListener, HasDragListener,
                            HasLeftRightListener, HasValueListener>())
      return false;
    if (e.template has_any<SkipWhenTabbing, DoesNotTakeFocus, ShouldHide>() ||
        is_disabled(e))
      return false;
    if (for_tab && (e.template has<HasFocusGroup>() ||
                    tray_parent_of(e.id) != ROOT))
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
    return true;
  }

  [[nodiscard]] bool is_focusable(const Entity &e, bool for_tab) const {
    return focusable_without_gates(e, for_tab) && is_input_allowed(e.id);
  }

  [[nodiscard]] bool is_tab_focusable(const Entity &e) const {
    return is_focusable(e, true);
  }

  [[nodiscard]] bool is_pointer_focusable(const Entity &e) const {
    return is_focusable(e, false);
  }

  // The group this control belongs to, ROOT when it belongs to none.
  // Ancestors only: a group isn't its own member, and a nested group's
  // members belong to the nested group rather than the one around it.
  [[nodiscard]] EntityID nearest_focus_group(EntityID id) const {
    EntityID cur = id;
    for (int depth = 0; depth < 64 && cur >= 0; ++depth) {
      OptEntity opt = UICollectionHolder::getEntityForID(cur);
      if (!opt.valid() || !opt.asE().template has<UIComponent>())
        return ROOT;
      cur = opt.asE().get<UIComponent>().parent;
      if (cur < 0)
        return ROOT;
      OptEntity parent = UICollectionHolder::getEntityForID(cur);
      if (!parent.valid())
        return ROOT;
      if (parent.asE().template has<HasFocusGroup>())
        return parent.asE().id;
    }
    return ROOT;
  }

  // The members arrows can reach this frame, in the context's tab order.
  // A group holding a focus scope contributes a stop to each scope, but
  // this still names the group whole; the arrow walk narrows it.
  [[nodiscard]] std::vector<EntityID>
  focus_group_members(EntityID group) const {
    std::vector<EntityID> members;
    for (EntityID id : focus_candidates())
      if (nearest_focus_group(id) == group)
        members.push_back(id);
    return members;
  }

  [[nodiscard]] std::vector<EntityID> build_tab_order() const {
    return build_tab_order_from(focus_candidates());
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

  // The control the keyboard thinks this is: a tray's child answers with
  // the tray, everything else with itself.
  [[nodiscard]] EntityID focus_owner(EntityID id) const {
    return effective_focus(id);
  }

  // The Tab stop a control belongs to: itself, or its group's stop in the
  // same scope. Focus can sit on a member that isn't the stop -- it was
  // clicked after the order was built, or it has since been disabled -- and
  // Tab still has to move relative to the group rather than to the front of
  // the screen.
  [[nodiscard]] EntityID
  tab_stop_for(EntityID id, const std::vector<EntityID> &order) const {
    if (std::find(order.begin(), order.end(), id) != order.end())
      return id;
    id = effective_focus(id);
    if (std::find(order.begin(), order.end(), id) != order.end())
      return id;
    // A clicked group root belongs to its own stop, even though it isn't a
    // member of it.
    OptEntity opt = UICollectionHolder::getEntityForID(id);
    const EntityID group =
        opt.valid() && opt.asE().template has<HasFocusGroup>()
            ? id
            : nearest_focus_group(id);
    if (group == ROOT)
      return ROOT;
    const EntityID scope = nearest_focus_scope(id);
    for (EntityID stop : order)
      if (nearest_focus_group(stop) == group &&
          nearest_focus_scope(stop) == scope)
        return stop;
    return ROOT;
  }

  void move_focus(int dir) {
    const std::vector<EntityID> order = build_tab_order();
    focus_order = order;
    const std::vector<EntityID> scoped = tab_order_for(focus_id, order);
    if (scoped.empty())
      return;
    const EntityID anchor = tab_stop_for(focus_id, scoped);
    const auto it = std::find(scoped.begin(), scoped.end(), anchor);
    if (it == scoped.end()) {
      set_focus(dir < 0 ? scoped.back() : scoped.front(),
                FocusSource::Explicit);
      return;
    }
    const long n = static_cast<long>(scoped.size());
    const long idx = (static_cast<long>(it - scoped.begin()) + dir) % n;
    set_focus(scoped[static_cast<std::size_t>(idx < 0 ? idx + n : idx)],
              FocusSource::Explicit);
  }

  // One frame's Tab list: build it, evict a disabled focus against last
  // frame's lists, then keep this frame's for the next one.
  void prepare_focus_order() {
    std::vector<EntityID> candidates = focus_candidates();
    focus_order = build_tab_order_from(candidates);
    evict_disabled_focus(candidates);
    previous_focus_candidates = std::move(candidates);
    previous_focus_order = focus_order;
  }

  void process_tabbing(EntityID id) {
    if (has_focus(id)) {
      bool forward = false, backward = false;
      if constexpr (magic_enum::enum_contains<InputAction>("WidgetNext")) {
        forward = pressed(InputAction::WidgetNext);
      }
      if constexpr (magic_enum::enum_contains<InputAction>("WidgetBack")) {
        backward = !forward && pressed(InputAction::WidgetBack);
      }
      // A group's arrows come before arrows_tab, and they don't answer to
      // it: asking for a focus group is asking for those arrows, the same
      // bargain a tray already makes with an app that owns its own
      // directional navigation. Arrows across the group's axis fall
      // through, so Down still leaves a toolbar row.
      const bool in_group =
          !forward && !backward && process_focus_group_arrows();
      if (!in_group && !forward && !backward) {
        // Arrow Up/Down move focus just like Tab / Shift+Tab, EXCEPT when
        // the focused element owns them (a tray stepping its children, a
        // spinbox adjusting a value) or the app has taken them over
        // wholesale.
        const bool arrows_navigate =
            theme.arrows_tab && !focused_consumes_directional_input();
        if (arrows_navigate) {
          if constexpr (magic_enum::enum_contains<InputAction>("WidgetDown")) {
            forward = pressed(InputAction::WidgetDown);
          }
          if constexpr (magic_enum::enum_contains<InputAction>("WidgetUp")) {
            backward = !forward && pressed(InputAction::WidgetUp);
          }
        }
      }
      if (forward) {
        bool reverse = false;
        if constexpr (magic_enum::enum_contains<InputAction>("WidgetMod")) {
          reverse = is_held_down(InputAction::WidgetMod);
        }
        move_focus(reverse ? -1 : 1);
      } else if (backward) {
        move_focus(-1);
      }
    }
    last_processed = id;
  }

  // World rectangles the game drew itself, at the z it drew them. A panel
  // tucked under one has to stop taking clicks there too, and only the
  // game knows where its nodes are. Declared each frame, like the UI.
  struct WorldOccluder {
    WorldCamera camera;
    float z = 0.f;
    RectangleType rect{};
  };
  std::vector<WorldOccluder> world_occluders;
  void add_world_occluder(WorldCamera camera, float z, RectangleType rect) {
    world_occluders.push_back({camera, z, rect});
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
      if (mods.has_scale()) {
        const RectangleType pr = parent.get<UIComponent>().rect();
        const float px = pr.x + pr.width * mods.origin_x;
        const float py = pr.y + pr.height * mods.origin_y;
        rect.x = px + (rect.x - px) * mods.total_scale_x();
        rect.y = py + (rect.y - py) * mods.total_scale_y();
        rect.width *= mods.total_scale_x();
        rect.height *= mods.total_scale_y();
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

static inline bool rects_differ(RectangleType a, RectangleType b) {
  const float eps = 0.01f;
  return std::fabs(a.x - b.x) > eps || std::fabs(a.y - b.y) > eps ||
         std::fabs(a.width - b.width) > eps ||
         std::fabs(a.height - b.height) > eps;
}

// The solved box behind a box that moved. Dashes rather than a second solid
// outline, because the inspector and the debug overlay draw both at once and
// the reader has to tell at a glance which one the pixels are under.
static inline void draw_layout_ghost(RectangleType rect, Color color) {
  const float dash = 7.f;
  const float gap = 5.f;
  const auto edge = [&](Vector2Type from, Vector2Type to) {
    const float length =
        std::sqrt((to.x - from.x) * (to.x - from.x) +
                  (to.y - from.y) * (to.y - from.y));
    if (length <= 0.f)
      return;
    for (float at = 0.f; at < length; at += dash + gap) {
      const float end = std::min(length, at + dash);
      draw_line_ex({from.x + (to.x - from.x) * at / length,
                    from.y + (to.y - from.y) * at / length},
                   {from.x + (to.x - from.x) * end / length,
                    from.y + (to.y - from.y) * end / length},
                   2.f, color);
    }
  };
  const Vector2Type tl{rect.x, rect.y};
  const Vector2Type tr{rect.x + rect.width, rect.y};
  const Vector2Type br{rect.x + rect.width, rect.y + rect.height};
  const Vector2Type bl{rect.x, rect.y + rect.height};
  edge(tl, tr);
  edge(tr, br);
  edge(br, bl);
  edge(bl, tl);
}

// The visual scale the rect actually got: the entity's own modifier
// times every ancestor's, the same chain apply_modifier and
// apply_ancestor_steps put the box through. Pinned type has to follow
// it, or scaling a card up grows the card and leaves its text behind.
// A zero or broken scale reads as 1, because a label that vanishes
// partway through an animation helps nobody debug the animation.
static inline float modifier_scale(const Entity &entity) {
  float out = 1.f;
  const auto take = [&out](const Entity &e) {
    if (e.has<HasUIModifiers>()) {
      const float s = e.get<HasUIModifiers>().scale;
      if (std::isfinite(s) && s > 0.f)
        out *= s;
    }
  };
  take(entity);
  if (!entity.has<UIComponent>())
    return out;
  EntityID pid = entity.get<UIComponent>().parent;
  for (int guard = 0; pid >= 0 && guard < 64; ++guard) {
    OptEntity opt = UICollectionHolder::getEntityForID(pid);
    if (!opt.valid() || !opt.asE().has<UIComponent>())
      break;
    take(opt.asE());
    pid = opt.asE().get<UIComponent>().parent;
  }
  return out;
}

static inline std::optional<Transform2D> resolve_matrix_transform(const Entity &entity);

// The outermost tilted ancestor, this entity included.
static inline const Entity *perspective_root(const Entity &entity) {
  const Entity *root = nullptr;
  const Entity *current = &entity;
  for (int depth = 0; depth < 64; ++depth) {
    if (current->has<HasPerspective>())
      root = current;
    if (!current->has<UIComponent>())
      break;
    OptEntity parent =
        UICollectionHolder::getEntityForID(current->get<UIComponent>().parent);
    if (!parent.valid())
      break;
    current = &parent.asE();
  }
  return root;
}

// The layout box a tilt was declared on. The matrix chain carries it
// from here; there is no capture box beside that chain.
static inline RectangleType perspective_flat_rect(const Entity &root) {
  return root.get<UIComponent>().rect();
}

// The outermost clip-path ancestor, this entity included.
static inline const Entity *clip_path_root(const Entity &entity) {
  const Entity *root = nullptr;
  const Entity *current = &entity;
  for (int depth = 0; depth < 64; ++depth) {
    if (current->has<HasClipPath>())
      root = current;
    if (!current->has<UIComponent>())
      break;
    OptEntity parent =
        UICollectionHolder::getEntityForID(current->get<UIComponent>().parent);
    if (!parent.valid())
      break;
    current = &parent.asE();
  }
  return root;
}

static inline RectangleType clip_path_flat_rect(const Entity &root) {
  if (resolve_matrix_transform(root))
    return root.get<UIComponent>().rect();
  RectangleType rect = root.get<UIComponent>().rect();
  if (root.has<HasUIModifiers>())
    rect = root.get<HasUIModifiers>().apply_modifier(rect);
  return apply_ancestor_transform(root, rect);
}

static inline std::vector<Vector2Type>
clip_path_layout_points(const Entity &root) {
  const RectangleType rect = clip_path_flat_rect(root);
  std::vector<Vector2Type> out;
  for (const Vector2Type p : root.get<HasClipPath>().path.points)
    out.push_back({rect.x + p.x * rect.width, rect.y + p.y * rect.height});
  return out;
}

// Polygon points in the space content painted in: layout points through
// the owner's one matrix, or the legacy screen points untouched.
static inline std::vector<Vector2Type>
clip_path_screen_points(const Entity &root) {
  auto out = clip_path_layout_points(root);
  if (const auto matrix = resolve_matrix_transform(root))
    for (auto &p : out)
      p = matrix->map(p);
  return out;
}

// Does this element's chain need a matrix, rather than a moved rect?
//
// Translation, scroll and rotation already compose exactly into
// (rect, rotation, pivot), and that path keeps every existing pixel: a
// label still clips to its own box, origins still snap, and nothing pays
// for a matrix. Scale is the one that never composed. The rect grew and
// the glyphs, border thickness, shadows and custom draws inside it did
// not, so a panel at 2x held 1x text in a 2x box.
//
// When a chain does scale, the element draws in layout coordinates under
// this matrix instead. Layout space is shared by the whole tree, which is
// what makes an ancestor's transform a plain composition rather than a
// change of basis per level.
inline bool modifiers_need_matrix(const HasUIModifiers &mods) {
  return mods.has_scale() || mods.skew_x != 0.f || mods.skew_y != 0.f ||
         mods.rotate_x != 0.f || mods.rotate_y != 0.f ||
         mods.clip_inset.has_value() || mods.layout_transform.has_value();
}

// Every clip inset in the chain, nearest first, as rectangles in the
// shared layout space. That's the payoff for keeping one space: an
// ancestor's mask needs no change of basis to apply to a descendant,
// even through a flip, because the fragment knows its layout position.
//
// Four is what the shader carries. A deeper stack keeps the nearest
// four and says so, rather than quietly dropping the closest clip,
// which is the one a reveal is usually animating.
static inline std::vector<ClipMask> clip_masks(const Entity &entity) {
  std::vector<ClipMask> out;
  const Entity *current = &entity;
  for (int guard = 0; current && guard < 64; ++guard) {
    if (current->has<HasUIModifiers>() && current->has<UIComponent>())
      if (const auto &inset = current->get<HasUIModifiers>().clip_inset)
        out.push_back({inset->apply(current->get<UIComponent>().rect()),
                       std::max(0.f, inset->feather)});
    if (!current->has<UIComponent>())
      break;
    OptEntity parent =
        UICollectionHolder::getEntityForID(current->get<UIComponent>().parent);
    current = parent.valid() ? &parent.asE() : nullptr;
  }
  if (out.size() > 4) {
    warn_once(1, "ui: {} clip insets in one chain, keeping the nearest 4",
              out.size());
    out.resize(4);
  }
  return out;
}

// Every ancestor step as one matrix, whether or not the chain needs the
// matrix path. A detached drag preview needs the transform it is leaving,
// including a plain rotation or scroll the rect path could have said.
static inline Transform2D ancestor_matrix_transform(const Entity &entity,
                                                    bool *needed = nullptr) {
  Transform2D total;
  if (!entity.has<UIComponent>())
    return total;
  EntityID pid = entity.get<UIComponent>().parent;
  for (int guard = 0; pid >= 0 && guard < 64; ++guard) {
    OptEntity opt_parent = UICollectionHolder::getEntityForID(pid);
    if (!opt_parent.valid() || !opt_parent.asE().has<UIComponent>())
      break;
    Entity &parent = opt_parent.asE();
    // A scroll view shifts its children before its own transform applies,
    // the order apply_ancestor_steps uses for rects.
    Transform2D step;
    if (parent.has<HasScrollView>()) {
      const HasScrollView &sv = parent.get<HasScrollView>();
      if (!(sv.auto_overflow && !sv.needs_scroll_y() && !sv.needs_scroll_x()))
        step = Transform2D::translation(-sv.scroll_offset.x,
                                        -sv.scroll_offset.y);
    }
    if (parent.has<HasUIModifiers>()) {
      const auto &mods = parent.get<HasUIModifiers>();
      if (needed)
        *needed = *needed || modifiers_need_matrix(mods);
      step = mods.local_transform(parent.get<UIComponent>().rect()) * step;
    }
    total = step * total;
    pid = parent.get<UIComponent>().parent;
  }
  return total;
}

static inline std::optional<Transform2D>
resolve_matrix_transform(const Entity &entity) {
  if (!entity.has<UIComponent>())
    return std::nullopt;
  Transform2D total;
  bool needed = false;
  if (entity.has<HasUIModifiers>()) {
    const auto &mods = entity.get<HasUIModifiers>();
    needed = modifiers_need_matrix(mods);
    total = mods.local_transform(entity.get<UIComponent>().rect());
  }
  total = ancestor_matrix_transform(entity, &needed) * total;
  if (!needed)
    return std::nullopt;
  return total;
}
// The panel this entity belongs to, itself included. Ancestry rather than
// a copied flag, so a reused imm entity cannot keep last frame's camera.
struct WorldPlacement {
  EntityID panel = -1;
  WorldAnchor anchor;
  [[nodiscard]] bool in_world() const { return panel >= 0; }
};
static inline WorldPlacement world_placement(const Entity &entity) {
  const Entity *current = &entity;
  for (int depth = 0; depth < 64; ++depth) {
    if (current->has<HasWorldAnchor>())
      return {current->id,
              static_cast<const WorldAnchor &>(
                  current->get<HasWorldAnchor>())};
    if (!current->has<UIComponent>())
      return {};
    OptEntity parent = UICollectionHolder::getEntityForID(
        current->get<UIComponent>().parent);
    if (!parent.valid())
      return {};
    current = &parent.asE();
  }
  return {};
}
static inline bool in_world_panel(const Entity &entity) {
  return world_placement(entity).in_world();
}
// A screen pointer in the coordinates this entity was laid out in. Draw and
// hit testing have to share this one conversion or they drift apart at
// every zoom but 1.
static inline Vector2Type pointer_in_entity_space(const Entity &entity,
                                                  Vector2Type screen) {
  const WorldPlacement place = world_placement(entity);
  return place.in_world() ? place.anchor.camera.screen_to_world(screen)
                          : screen;
}

// Where an element's layout rect actually is in its own painting space,
// as the axis-aligned box round it. That space is the screen for ordinary
// UI and world units inside a world panel; on_screen_bounds() below is
// the camera-aware spelling for audits and overlays. Exact for scale and
// translation; for rotation it's the box round the turned corners.
static inline RectangleType screen_bounds(const Entity &entity,
                                          RectangleType rect) {
  if (const auto matrix = resolve_matrix_transform(entity))
    return matrix->bounds(rect);
  RectangleType r = rect;
  if (entity.has<HasUIModifiers>())
    r = entity.get<HasUIModifiers>().apply_modifier(r);
  const WorldTransform world = resolve_world_transform(entity, r);
  if (world.rotation == 0.f)
    return world.rect;
  return Transform2D::about(world.rot_center,
                            Transform2D::rotation_deg(world.rotation))
      .bounds(world.rect);
}

static inline RectangleType entity_space_to_screen(const Entity &entity,
                                                   RectangleType rect) {
  const WorldPlacement place = world_placement(entity);
  return place.in_world()
             ? place.anchor.camera.transform().bounds(rect)
             : rect;
}
static inline RectangleType on_screen_bounds(const Entity &entity,
                                             RectangleType rect) {
  return entity_space_to_screen(entity, screen_bounds(entity, rect));
}

} // namespace detail

// Where an element's pixels actually are, as an axis-aligned box.
//
// cmp.rect() is the solver's answer. A flow translate, a scale, a scroll
// offset or anything an ancestor did moves the drawing without moving that
// rect, so a debug tool that prints cmp.rect() alone points at empty space
// and leaves the reader to work out the difference. This applies the
// element's own modifiers and then resolves the ancestor chain through
// detail::on_screen_bounds, which is the same composition the
// renderer and hit testing use. Recomputing it here would have been shorter
// and would have drifted the first time scroll or rotation changed.
//
// Rotation is why the promise is bounds rather than the box itself: a rect
// can't carry an angle, so this returns the smallest axis-aligned box holding
// the turned element. For an unrotated element that's exactly the drawn box.
// Clipping isn't applied, so an element scissored out of a scroll viewport
// still reports where it would have drawn; hit testing keeps its own clipped
// rect, and the inspector picks through that one.
//
// An absolute element needs no special case. Its offset became layout
// position during component init and its modifier translate was cleared, so
// there's nothing here to apply twice.
inline RectangleType final_rect(const Entity &entity) {
  if (!entity.has<UIComponent>())
    return {};
  // One bounds path: the matrix when there is one, the rect chain when
  // there isn't, and the world camera on top of either.
  return detail::on_screen_bounds(entity, entity.get<UIComponent>().rect());
}
// The box an element occupies on screen, transforms and ancestors
// included. Layout audits, overlap checks and anything placing something
// beside a widget want this rather than cmp.rect(), which is where layout
// put it before anyone scaled or turned its parent.
inline RectangleType transformed_bounds(const Entity &entity) {
  if (!entity.has<UIComponent>())
    return {};
  return detail::on_screen_bounds(entity, entity.get<UIComponent>().rect());
}

} // namespace ui

} // namespace afterhours
