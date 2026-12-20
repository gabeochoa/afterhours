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

#include "../../config.h"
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

/// Every action compiled UI code can ask for, named the way a host enum
/// names it. This is the widget and menu vocabulary only: text editing
/// still resolves its names in the typed text_input path, where a missing
/// enumerator falls back to a default chord rather than answering no.
enum struct UIAction {
  WidgetMod,
  WidgetNext,
  WidgetBack,
  WidgetPress,
  WidgetLeft,
  WidgetRight,
  WidgetUp,
  WidgetDown,
  MenuBack,
};

/// The typed shell's action state, erased to function pointers.
///
/// Function pointers, never a frame's answers computed up front, because
/// pressed() consumes: who asks first, and whether an earlier branch
/// already left, is the behaviour. A bool per action would hand the same
/// MenuBack to the dropdown, the menu under it and the screen, and would
/// consume arrows for widgets that never held focus. Each call here lands
/// in UIContext<InputAction> at the moment the compiled body makes it, in
/// the order it makes it, short circuits included.
///
/// `has` is the enum's shape rather than its input. Code that used to be
/// guarded on WidgetNext existing still needs to know the enumerator is
/// absent: answering no to WidgetNext is not the same, because the
/// WidgetDown nested under it must stay unconsumed.
///
/// Synchronous and borrowed: `context` is the shell, so a port lives for
/// one call and is never stored. Storing one in the core would also point
/// at the old address after a move. A default port has no actions.
struct UIActionPort {
  void *context = nullptr;
  bool (*has_fn)(UIAction) = nullptr;
  bool (*pressed_fn)(void *, UIAction) = nullptr;
  bool (*pressed_exact_fn)(void *, UIAction) = nullptr;
  bool (*pressed_or_repeat_fn)(void *, UIAction) = nullptr;
  bool (*is_held_down_fn)(void *, UIAction) = nullptr;

  [[nodiscard]] bool has(UIAction action) const {
    return has_fn && has_fn(action);
  }

  [[nodiscard]] bool pressed(UIAction action) const {
    return pressed_fn && pressed_fn(context, action);
  }

  [[nodiscard]] bool pressed_exact(UIAction action) const {
    return pressed_exact_fn && pressed_exact_fn(context, action);
  }

  [[nodiscard]] bool pressed_or_repeat(UIAction action) const {
    return pressed_or_repeat_fn && pressed_or_repeat_fn(context, action);
  }

  // Consumes the held bit, exactly as UIContext::is_held_down does.
  [[nodiscard]] bool is_held_down(UIAction action) const {
    return is_held_down_fn && is_held_down_fn(context, action);
  }
};

namespace detail {

// One UIAction in a host enum, or nothing when the enum does not carry
// it. A switch over requires rather than a magic_enum name lookup, for
// two reasons: tabbing asks every frame and the answer was known when the
// shell was instantiated, and a name lookup cannot see an alias, so
// `MenuBack = Escape` would have stopped closing dropdowns. The index
// check is the bound the rest of the context already lives under: the
// action bitsets are magic_enum's, so an enumerator it cannot index
// answers as absent here instead of aborting in pressed_or_repeat.
// Values need not be in any order and need not be dense.
template <typename InputAction>
constexpr std::optional<InputAction> indexed_action(InputAction value) {
  return magic_enum::enum_index<InputAction>(value).has_value()
             ? std::optional<InputAction>(value)
             : std::nullopt;
}

template <typename InputAction>
constexpr std::optional<InputAction> ui_action_value(UIAction action) {
  switch (action) {
  case UIAction::WidgetMod:
    if constexpr (requires { InputAction::WidgetMod; })
      return indexed_action(InputAction::WidgetMod);
    return std::nullopt;
  case UIAction::WidgetNext:
    if constexpr (requires { InputAction::WidgetNext; })
      return indexed_action(InputAction::WidgetNext);
    return std::nullopt;
  case UIAction::WidgetBack:
    if constexpr (requires { InputAction::WidgetBack; })
      return indexed_action(InputAction::WidgetBack);
    return std::nullopt;
  case UIAction::WidgetPress:
    if constexpr (requires { InputAction::WidgetPress; })
      return indexed_action(InputAction::WidgetPress);
    return std::nullopt;
  case UIAction::WidgetLeft:
    if constexpr (requires { InputAction::WidgetLeft; })
      return indexed_action(InputAction::WidgetLeft);
    return std::nullopt;
  case UIAction::WidgetRight:
    if constexpr (requires { InputAction::WidgetRight; })
      return indexed_action(InputAction::WidgetRight);
    return std::nullopt;
  case UIAction::WidgetUp:
    if constexpr (requires { InputAction::WidgetUp; })
      return indexed_action(InputAction::WidgetUp);
    return std::nullopt;
  case UIAction::WidgetDown:
    if constexpr (requires { InputAction::WidgetDown; })
      return indexed_action(InputAction::WidgetDown);
    return std::nullopt;
  case UIAction::MenuBack:
    if constexpr (requires { InputAction::MenuBack; })
      return indexed_action(InputAction::MenuBack);
    return std::nullopt;
  }
  return std::nullopt;
}

// For a widget that named an enumerator directly and so did not compile
// without it. A port answers no, which would turn that into a dropdown
// Escape silently does not close.
template <typename InputAction>
constexpr bool has_ui_action(UIAction action) {
  return ui_action_value<InputAction>(action).has_value();
}

} // namespace detail

/// The UI context with the action enum taken out: focus, mouse, theme,
/// deferred work, gates, selection and the render queue. Only action
/// state, consumption, shortcuts and tabbing ever named the enum, and
/// tabbing and shortcuts only need it through UIActionPort and an int, so
/// this half compiles once instead of once per host enum.
///
/// Deliberately not a BaseComponent. A core that could be added to an
/// entity would get a component id of its own, and then has_child_of and
/// the singleton would have two things to find: the context an app
/// registered, and a bare core somebody added beside it, with focus in
/// one and actions in the other. get_type_id static_asserts on it, so
/// addComponent<UIContextCore> and has_child_of<UIContextCore> do not
/// compile at all. The component is UIContext<InputAction>, it stays
/// final, and it hands out references to this.
struct UIContextCore {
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

  // Screen dimensions in pixels, set each frame by the layout system.
  // Used by rendering to resolve ScreenPercent font sizes.
  float screen_width = 0.f;
  float screen_height = 0.f;

  Theme theme;

  // Teardown a handler asks for inline would free what it is running inside.
  std::vector<std::function<void()>> deferred;

  void defer(std::function<void()> fn) { deferred.push_back(std::move(fn)); }

  // Copies first, so a callback may defer more work.
  void run_deferred();

  // Prefer this over assigning `theme` directly. Colour resolution and layout
  // metrics are read through ThemeDefaults by code that cannot see this
  // context, so the setter pushes there too and the change applies to sizing
  // as well as to colour. It lasts one frame: ThemeDefaults::begin_frame
  // restores the app's configured theme, so a per-screen theme cannot leak
  // into whatever renders next.
  void set_theme(const Theme &t);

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
  void add_input_gate(const std::string &name, InputGate gate);

  // Remove an input gate by name
  void remove_input_gate(const std::string &name);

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
  [[nodiscard]] std::string_view selected_text() const;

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

  [[nodiscard]] EntityID entity_by_debug_name(std::string_view name) const;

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
  EntityID resolve_focus_target(EntityID id) const;

  void set_focus(EntityID id, FocusSource src = FocusSource::Explicit,
                 const std::source_location loc =
                     std::source_location::current());

  [[nodiscard]] EntityHandle capture_focus() const;

  bool restore_focus(EntityHandle handle);

  // :focus-visible: the ring exists for users who cannot see a pointer.
  [[nodiscard]] bool focus_visible() const {
    return focus_modality != FocusSource::Pointer;
  }

  // "Pointer at systems.h:331", for a diagnostic to print.
  [[nodiscard]] std::string focus_origin() const;

  // Walks UP: the tree is cleared each frame, so a caller asking before it has
  // re-added its children would see an empty subtree. Bounded to avoid a hang.
  [[nodiscard]] bool contains_in_subtree(EntityID ancestor,
                                         EntityID descendant) const;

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
  [[nodiscard]] bool is_right_click(EntityID id) const;
  [[nodiscard]] bool is_middle_click(EntityID id) const;
  [[nodiscard]] bool is_double_click(EntityID id) const;
  [[nodiscard]] bool is_triple_click(EntityID id) const;
  /// Previous frame's answer. Use this while building a screen: hot_id is not
  /// resolved until after.
  [[nodiscard]] bool mouse_was_in_subtree(EntityID id) const {
    return contains_in_subtree(id, prev_hot_id);
  }
  /// Does focus sit on this element or anything inside it?
  [[nodiscard]] bool focus_in_subtree(EntityID id) const {
    return contains_in_subtree(id, focus_id);
  }

  void active_if_mouse_inside(EntityID id, RectangleType rect);

  void reset_core();

  void try_to_grab(EntityID id, UIActionPort actions);

  bool pressed_forward_navigation(UIActionPort actions);

  /// Once per element; otherwise a right-click there is a silent no-op.
  void warn_if_not_hit_testable(EntityID id, const char *query) const;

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

  [[nodiscard]] bool mouse_activates(EntityID id) const;

  // The walk half of UIContext::dispatch_focused_shortcut: offer the
  // action, as the int the shortcuts are stored under, to the focused
  // element and its ancestors. Clearing the action state on a hit is
  // the shell's, because only it knows the enum.
  bool dispatch_shortcut_to_focus(int wanted);

  // Does the focused element own WidgetUp/WidgetDown? When true they belong to
  // it and must not move focus.
  [[nodiscard]] bool focused_consumes_directional_input() const;

  [[nodiscard]] bool is_tab_focusable(const Entity &e) const;

  [[nodiscard]] std::vector<EntityID> build_tab_order() const;

  [[nodiscard]] EntityID nearest_focus_scope(EntityID id) const;

  [[nodiscard]] std::vector<EntityID>
  tab_order_for(EntityID focused, const std::vector<EntityID> &order) const;

  void move_focus(int dir);

  void process_tabbing(EntityID id, UIActionPort actions);

  std::vector<RenderInfo> render_cmds;

  void queue_render(RenderInfo &&info) { render_cmds.emplace_back(info); }
};

/// The typed shell, and the only context that is a component. It owns the
/// action state whose width and values are the host enum's, answers the
/// consuming queries, and forwards everything else to the core it derives
/// from, so `ctx.focus_id`, `ctx.theme` and the rest read as they always
/// did. Layout changed to get here: the core's fields come first and the
/// action fields after them, which is why the compiled ABI version moved.
///
/// final for the same reason as FontManager: the render systems look it up
/// with has_child_of on every entity, every frame.
template <typename InputAction>
struct UIContext final : BaseComponent, UIContextCore {
  using value_type = InputAction;

  // TODO move to input system
  using InputBitset = std::bitset<magic_enum::enum_count<InputAction>()>;

  InputAction last_action = InputAction::None;
  uint8_t last_action_modifiers = 0;
  InputBitset all_actions;
  InputBitset all_actions_repeat;

  // This context as the part compiled code takes. A reference to the base
  // subobject, never a second component and never a copy: focus written
  // through it is the focus the systems read.
  [[nodiscard]] UIContextCore &core() { return *this; }
  [[nodiscard]] const UIContextCore &core() const { return *this; }

  // The consuming queries, erased. Made per call, because it points here.
  [[nodiscard]] UIActionPort action_port() {
    return {this, &port_has, &port_pressed, &port_pressed_exact,
            &port_pressed_or_repeat, &port_is_held_down};
  }

  void reset() {
    reset_core();
    last_action = InputAction::None;
    last_action_modifiers = 0;
    all_actions.reset();
    all_actions_repeat.reset();
  }

  using UIContextCore::pressed_forward_navigation;
  using UIContextCore::process_tabbing;
  using UIContextCore::try_to_grab;

  void try_to_grab(EntityID id) { try_to_grab(id, action_port()); }

  bool pressed_forward_navigation() {
    return pressed_forward_navigation(action_port());
  }

  void process_tabbing(EntityID id) { process_tabbing(id, action_port()); }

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
    if (!dispatch_shortcut_to_focus(static_cast<int>(action)))
      return false;
    last_action = InputAction::None;
    last_action_modifiers = 0;
    const auto idx = magic_enum::enum_index<InputAction>(action);
    if (idx.has_value()) {
      all_actions.reset(idx.value());
      all_actions_repeat.reset(idx.value());
    }
    return true;
  }

private:
  static bool port_has(UIAction action) {
    return detail::ui_action_value<InputAction>(action).has_value();
  }

  static bool port_pressed(void *context, UIAction action) {
    const auto value = detail::ui_action_value<InputAction>(action);
    return value && static_cast<UIContext *>(context)->pressed(*value);
  }

  static bool port_pressed_exact(void *context, UIAction action) {
    const auto value = detail::ui_action_value<InputAction>(action);
    return value && static_cast<UIContext *>(context)->pressed_exact(*value);
  }

  static bool port_pressed_or_repeat(void *context, UIAction action) {
    const auto value = detail::ui_action_value<InputAction>(action);
    return value &&
           static_cast<UIContext *>(context)->pressed_or_repeat(*value);
  }

  static bool port_is_held_down(void *context, UIAction action) {
    const auto value = detail::ui_action_value<InputAction>(action);
    return value && static_cast<UIContext *>(context)->is_held_down(*value);
  }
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

#ifndef AH_COMPILED
#include "context_impl.h"
#endif
