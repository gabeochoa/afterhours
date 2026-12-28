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
// NOTE: there is no ValueUp/ValueDown action pair. Navigation and value
// adjustment are the SAME two keys, and this component is the only thing
// telling them apart. If dedicated value actions are ever added, they collide
// with this and the collision is silent, because process_tabbing resolves
// actions with `if constexpr` on their names.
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
  Explicit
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
};

struct FocusReturnToken {
  EntityHandle handle = EntityHandle::invalid();
  std::optional<SemanticFocusIdentity> identity;
};

struct FocusReturnPoint {
  std::string overlay;
  std::optional<SemanticFocusRequest> request;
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
  // A keyboard/gamepad-first screen knows its first control should wear the
  // ring on frame 1. This is that statement, rather than a game forcing
  // has_interacted and thereby claiming an interaction happened. It only
  // covers the pristine state: once input arrives, the ordinary
  // :focus-visible rules decide.
  bool show_initial_focus = false;
  std::optional<SemanticFocusRequest> pending_semantic_focus;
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

  void set_focus(EntityID id, FocusSource src = FocusSource::Explicit,
                 const std::source_location loc =
                     std::source_location::current()) {
    id = resolve_focus_target(id);
    if (src != FocusSource::Grab)
      pending_semantic_focus.reset();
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
    set_focus(target.id, FocusSource::Explicit);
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
    return tab_focusable_without_gates(entity);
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
        pending_semantic_focus.reset();
        focused_ids.insert(concrete);
        set_focus(id, FocusSource::Explicit);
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
                                     std::move(still_valid)};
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

  // :focus-visible: the ring exists for users who cannot see a pointer.
  [[nodiscard]] bool focus_visible() const {
    return focus_modality != FocusSource::Pointer;
  }

  // "Pointer at systems.h:331", for a diagnostic to print.
  [[nodiscard]] std::string focus_origin() const {
    const char *src = focus_source == FocusSource::Grab      ? "Grab"
                      : focus_source == FocusSource::Pointer ? "Pointer"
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
    prev_focus_index = -1;
    render_cmds.clear();
    input_gates.clear();
    pending_semantic_focus.reset();
    focus_return_stack.clear();
    last_action = InputAction::None;
    last_action_modifiers = 0;
    all_actions.reset();
    all_actions_repeat.reset();
  }

  void try_to_grab(EntityID id) {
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

  // Does the focused element own WidgetUp/WidgetDown? When true they belong to
  // it and must not move focus.
  [[nodiscard]] bool focused_consumes_directional_input() const {
    if (focus_id == ROOT)
      return false;
    OptEntity opt = UICollectionHolder::getEntityForID(focus_id);
    return opt.valid() &&
           opt.asE().template has<ConsumesDirectionalInput>();
  }

  [[nodiscard]] bool tab_focusable_without_gates(const Entity &e) const {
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
    return true;
  }

  [[nodiscard]] bool is_tab_focusable(const Entity &e) const {
    return tab_focusable_without_gates(e) && is_input_allowed(e.id);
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

  void move_focus(int dir) {
    const std::vector<EntityID> order = build_tab_order();
    focus_order = order;
    const std::vector<EntityID> scoped = tab_order_for(focus_id, order);
    if (scoped.empty())
      return;
    const auto it = std::find(scoped.begin(), scoped.end(), focus_id);
    if (it == scoped.end()) {
      set_focus(dir < 0 ? scoped.back() : scoped.front(),
                FocusSource::Explicit);
      return;
    }
    const long n = static_cast<long>(scoped.size());
    const long idx = (static_cast<long>(it - scoped.begin()) + dir) % n;
    set_focus(scoped[static_cast<size_t>(idx < 0 ? idx + n : idx)],
              FocusSource::Explicit);
  }

  void process_tabbing(EntityID id) {
    if (has_focus(id)) {
      // Arrow Up/Down move focus just like Tab / Shift+Tab, EXCEPT when the
      // focused element owns them (a tray stepping its children, a spinbox
      // adjusting a value) or the app has taken them over wholesale.
      const bool arrows_navigate =
          theme.arrows_tab && !focused_consumes_directional_input();
      bool forward = false, backward = false;
      if constexpr (magic_enum::enum_contains<InputAction>("WidgetNext")) {
        forward = pressed(InputAction::WidgetNext);
        if constexpr (magic_enum::enum_contains<InputAction>("WidgetDown")) {
          if (arrows_navigate && pressed(InputAction::WidgetDown))
            forward = true;
        }
      }
      if constexpr (magic_enum::enum_contains<InputAction>("WidgetBack")) {
        backward = pressed(InputAction::WidgetBack);
        if constexpr (magic_enum::enum_contains<InputAction>("WidgetUp")) {
          if (arrows_navigate && pressed(InputAction::WidgetUp))
            backward = true;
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

} // namespace detail

// Where an element's pixels actually are, as an axis-aligned box.
//
// cmp.rect() is the solver's answer. A flow translate, a scale, a scroll
// offset or anything an ancestor did moves the drawing without moving that
// rect, so a debug tool that prints cmp.rect() alone points at empty space
// and leaves the reader to work out the difference. This applies the
// element's own modifiers and then resolves the ancestor chain through
// detail::resolve_world_transform, which is the same composition the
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
  RectangleType rect = entity.get<UIComponent>().rect();
  if (entity.has<HasUIModifiers>())
    rect = entity.get<HasUIModifiers>().apply_modifier(rect);
  const detail::WorldTransform world =
      detail::resolve_world_transform(entity, rect);
  if (world.rotation == 0.f)
    return world.rect;
  const RectangleType r = world.rect;
  float min_x = 0.f, min_y = 0.f, max_x = 0.f, max_y = 0.f;
  const Vector2Type corners[] = {{r.x, r.y},
                                 {r.x + r.width, r.y},
                                 {r.x + r.width, r.y + r.height},
                                 {r.x, r.y + r.height}};
  for (int i = 0; i < 4; ++i) {
    const Vector2Type c = detail::rotate_point_around(
        corners[i], world.rot_center, world.rotation);
    if (i == 0) {
      min_x = max_x = c.x;
      min_y = max_y = c.y;
    } else {
      min_x = std::min(min_x, c.x);
      min_y = std::min(min_y, c.y);
      max_x = std::max(max_x, c.x);
      max_y = std::max(max_y, c.y);
    }
  }
  return {min_x, min_y, max_x - min_x, max_y - min_y};
}

} // namespace ui

} // namespace afterhours
