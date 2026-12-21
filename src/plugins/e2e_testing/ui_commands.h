// E2E Testing Framework - UI Plugin Integration
// Automatic command handlers for UI components
// Include this if you're using both e2e_testing and ui plugins
#pragma once

#include <algorithm>

#include "../../capture.h"
#include "../key_codes.h"
#include "command_handlers.h"
#include "draw_commands.h"
#include "e2e_testing.h"
#include "pending_command.h"
#include "perf_commands.h"
#include "test_input.h"

#include "../autolayout.h"
#include "../clipboard.h"
#include "../ui/components.h"
#include "../ui/context.h"
#include "../ui.h"
#include "../ui/text_input/state.h"
#include "../ui/text_input/text_area_state.h"
#include "../ui/ui_collection.h"

#include <charconv>
#include <cmath>
#include <cstdlib>
#include <format>
#include <functional>
#include <map>
#include <string_view>
#include <unordered_map>
#include <magic_enum/magic_enum.hpp>

namespace afterhours {
namespace testing {
namespace ui_commands {

inline EntityQuery<> ui_query() {
  return EntityQuery<>(ui::UICollectionHolder::get().collection,
                       {.ignore_temp_warning = true});
}

// Helper: get the screen-space rect of a UI component, the same way render
// and hit-test place it. Read-only, so a const view of the entity is enough.
inline RectangleType get_screen_rect(const Entity &entity) {
  const auto &cmp = entity.get<ui::UIComponent>();
  RectangleType rect = cmp.rect();
  if (entity.has<ui::HasUIModifiers>()) {
    rect = entity.get<ui::HasUIModifiers>().apply_modifier(rect);
  }
  return ui::detail::apply_ancestor_transform(entity, rect);
}

// Centre of an element's visible (clipped) rect; nullopt when fully
// clipped, so clicks land on a point the user could actually hit.
inline std::optional<Position> visible_center(const Entity &entity) {
  auto rect = ui::detail::hit_rect(entity, entity.get<ui::UIComponent>());
  if (rect.width <= 0.f || rect.height <= 0.f) return std::nullopt;
  return Position{rect.x + rect.width / 2, rect.y + rect.height / 2};
}

enum struct UIMatchKind {
  DebugName,
  TextSubstring,
  TextExact,
};

enum struct UIVisibility {
  Any,
  Rendered,
  RenderedPartiallyVisible,
  Clickable,
  // Produced by the most recent UI build, on screen or not. A widget
  // whose imm call stopped keeps its entity, rect and debug name for
  // `ui_retire_grace_frames` (90) frames, so Any counts that ghost
  // beside the live copy that replaced it and the lookup reads
  // ambiguous; Rendered goes the other way and loses a field built
  // below the fold. This is the build ledger's own answer.
  BuiltLastFrame,
};

// Who the most recent build produced, read off `existing_ui_elements`
// once per lookup rather than scanned per candidate. The latest stamp
// any live record carries is that build, whichever side of it a
// handler runs on: before the build the retirement sweep has already
// bumped `ui_build_frame`, after it the live widgets carry the new
// number and the ghosts do not, and the maximum is right both times.
// An entity with no record was made by hand, outside mk(), and has no
// stamp to read; it answers with the rendered flag, which is what
// every other command already asked it.
struct BuiltLedger {
  std::unordered_map<EntityID, bool> recorded;
};
inline BuiltLedger built_ledger() {
  std::unordered_map<EntityID, size_t> stamps;
  size_t latest = 0;
  bool any = false;
  for (const auto &[hash, record] : ui::imm::existing_ui_elements) {
    (void)hash;
    if (!ui::imm::live_ui_entity(record.entity, record.id)) continue;
    size_t &stamp = stamps[record.id];
    stamp = std::max(stamp, record.last_built_frame);
    latest = std::max(latest, record.last_built_frame);
    any = true;
  }
  BuiltLedger ledger;
  if (any)
    for (const auto &[id, stamp] : stamps)
      ledger.recorded[id] = stamp == latest;
  return ledger;
}
inline bool built_last_frame(const Entity &entity, const BuiltLedger &ledger) {
  if (const auto it = ledger.recorded.find(entity.id);
      it != ledger.recorded.end())
    return it->second;
  return entity.has<ui::UIComponent>() &&
         entity.get<ui::UIComponent>().was_rendered_to_screen;
}
inline bool built_last_frame(const Entity &entity) {
  return built_last_frame(entity, built_ledger());
}
inline bool is_within_scope(const Entity &entity, EntityID scope);
inline bool is_partially_visible(const Entity &entity);
inline std::string describe_candidate(Entity &entity) {
  auto rect = get_screen_rect(entity);
  std::string desc = std::format("#{} @({},{})", entity.id,
                                 std::lroundf(rect.x), std::lroundf(rect.y));
  EntityID cur = entity.has<ui::UIComponent>()
                     ? entity.get<ui::UIComponent>().parent
                     : -1;
  for (int depth = 0; depth < 64 && cur != -1; ++depth) {
    auto opt = ui::UICollectionHolder::getEntityForID(cur);
    if (!opt.valid()) break;
    if (opt.asE().template has<ui::UIComponentDebug>()) {
      auto &dbg = opt.asE().template get<ui::UIComponentDebug>();
      if (!dbg.name_value.empty()) {
        desc += std::format(" under '{}'", dbg.name());
        break;
      }
    }
    cur = opt.asE().template has<ui::UIComponent>()
              ? opt.asE().template get<ui::UIComponent>().parent
              : -1;
  }
  return desc;
}

inline RefEntities resolve_ui_candidates(
    const std::string &needle, EntityID scope, UIMatchKind kind,
    UIVisibility vis,
    const std::function<bool(Entity &)> &extra = nullptr) {
  RefEntities out;
  const BuiltLedger ledger =
      vis == UIVisibility::BuiltLastFrame ? built_ledger() : BuiltLedger{};
  // TODO: make kind/visibility first-class query modifiers (whereRendered/whereClickable?) instead of hand-rolled predicates here.
  for (Entity &e : ui_query()
           .whereHasComponent<ui::UIComponent>()
           .whereLambdaIf(kind == UIMatchKind::DebugName,
                          [&](const Entity &cand) {
                            return cand.has<ui::UIComponentDebug>() &&
                                   cand.get<ui::UIComponentDebug>().name() ==
                                       needle;
                          })
           .whereLambdaIf(kind == UIMatchKind::TextExact,
                          [&](const Entity &cand) {
                            return cand.has<ui::HasLabel>() &&
                                   cand.get<ui::HasLabel>().label == needle;
                          })
           .whereLambdaIf(kind == UIMatchKind::TextSubstring,
                          [&](const Entity &cand) {
                            return cand.has<ui::HasLabel>() &&
                                   cand.get<ui::HasLabel>().label.find(
                                       needle) != std::string::npos;
                          })
           .whereLambdaIf(scope != -1,
                          [&](const Entity &cand) {
                            return is_within_scope(cand, scope);
                          })
           .whereLambdaIf(vis == UIVisibility::Rendered,
                          [&](const Entity &cand) {
                            return cand.get<ui::UIComponent>()
                                .was_rendered_to_screen;
                          })
           .whereLambdaIf(vis == UIVisibility::RenderedPartiallyVisible,
                          [&](const Entity &cand) {
                            return cand.get<ui::UIComponent>()
                                       .was_rendered_to_screen &&
                                   is_partially_visible(cand);
                          })
           .whereLambdaIf(vis == UIVisibility::Clickable,
                          [&](const Entity &cand) {
                            return cand.get<ui::UIComponent>()
                                       .was_rendered_to_screen &&
                                   visible_center(const_cast<Entity &>(cand))
                                       .has_value();
                          })
           .whereLambdaIf(vis == UIVisibility::BuiltLastFrame,
                          [&](const Entity &cand) {
                            return built_last_frame(cand, ledger);
                          })
           .gen()) {
    if (extra && !extra(e)) continue;
    out.push_back(e);
  }
  return out;
}

inline std::string describe_candidates(RefEntities &candidates) {
  std::string list;
  for (Entity &e : candidates) {
    if (!list.empty()) list += "; ";
    list += describe_candidate(e);
  }
  return list;
}

struct UIResolution {
  OptEntity entity;
  std::string ambiguous;
};

inline UIResolution resolve_ui_single(
    const std::string &needle, EntityID scope, UIMatchKind kind,
    UIVisibility vis,
    const std::function<bool(Entity &)> &extra = nullptr) {
  auto candidates = resolve_ui_candidates(needle, scope, kind, vis, extra);
  UIResolution out;
  if (candidates.size() == 1) {
    out.entity = candidates[0];
    return out;
  }
  if (candidates.empty()) return out;
  std::string list;
  for (Entity &e : candidates) {
    if (!list.empty()) list += "; ";
    list += describe_candidate(e);
  }
  out.ambiguous =
      std::format("{} elements match '{}'; scope it with under=<scope> "
                  "(in=<scope> accepted as alias) — candidates: {}",
                  candidates.size(), needle, list);
  return out;
}

enum struct ScopeStatus { Ok, NotFound, Ambiguous };
struct ScopeOutcome {
  ScopeStatus status = ScopeStatus::NotFound;
  EntityID id = -1;
  size_t count = 0;
};
inline ScopeOutcome resolve_scope_entity(const std::string &scope_name) {
  ScopeOutcome out;
  const BuiltLedger ledger = built_ledger();
  for (Entity &e : ui_query()
           .whereHasComponent<ui::UIComponentDebug>()
           .whereLambda([&](const Entity &cand) {
             return cand.get<ui::UIComponentDebug>().name_value == scope_name &&
                    built_last_frame(cand, ledger);
           })
           .gen()) {
    out.id = e.id;
    out.count++;
  }
  if (out.count == 0)
    out.status = ScopeStatus::NotFound;
  else if (out.count == 1)
    out.status = ScopeStatus::Ok;
  else
    out.status = ScopeStatus::Ambiguous;
  return out;
}
inline std::vector<std::string> strip_trailing_scope(
    const PendingE2ECommand &cmd, size_t start, size_t min_positionals,
    std::string &scope_name, std::string &error) {
  std::vector<std::string> pos;
  size_t end = cmd.args.size();
  while (end > start + min_positionals) {
    const std::string &tok = cmd.args[end - 1];
    if (!tok.starts_with("under=") && !tok.starts_with("in=")) break;
    std::string value = tok.substr(tok.find('=') + 1);
    if (!scope_name.empty() && scope_name != value) {
      error = std::format(
          "duplicate scope '{}' and '{}'; name one element of the subtree",
          scope_name, value);
      break;
    }
    scope_name = value;
    end--;
  }
  for (size_t i = start; i < end; i++)
    pos.push_back(cmd.args[i]);
  return pos;
}
inline std::vector<std::string> split_scope_props(
    const PendingE2ECommand &cmd, size_t start, std::string &scope_name,
    std::string &error) {
  std::vector<std::string> rest;
  for (size_t i = start; i < cmd.args.size(); i++) {
    const std::string &tok = cmd.args[i];
    if (tok.starts_with("under=") || tok.starts_with("in=")) {
      std::string value = tok.substr(tok.find('=') + 1);
      if (!scope_name.empty() && scope_name != value) {
        error = std::format(
            "duplicate scope '{}' and '{}'; name one element of the subtree",
            scope_name, value);
        continue;
      }
      scope_name = value;
    } else {
      rest.push_back(tok);
    }
  }
  return rest;
}
inline bool scope_or_done(PendingE2ECommand &cmd,
                          const std::string &cmd_label,
                          const std::string &scope_name,
                          bool retry_when_missing, EntityID &scope) {
  if (scope_name.empty()) return true;
  auto so = resolve_scope_entity(scope_name);
  if (so.status == ScopeStatus::Ambiguous) {
    cmd.fail(std::format(
        "{}: scope '{}' matches {} elements; scope it with a distinct "
        "ancestor name",
        cmd_label, scope_name, so.count));
    return false;
  }
  if (so.status == ScopeStatus::NotFound) {
    const std::string msg =
        std::format("{}: scope '{}' not found", cmd_label, scope_name);
    if (retry_when_missing)
      cmd.retry_with(msg);
    else
      cmd.fail(msg);
    return false;
  }
  scope = so.id;
  return true;
}
struct ElementPointResult {
  std::optional<Position> point;
  std::string error;
};
inline ElementPointResult element_point(
    const std::string &name, const std::vector<std::string> &off,
    bool use_offset, EntityID scope) {
  ElementPointResult r;
  auto res = resolve_ui_single(name, scope, UIMatchKind::DebugName,
                               UIVisibility::Any);
  if (!res.ambiguous.empty()) {
    r.error = res.ambiguous;
    return r;
  }
  if (!res.entity) return r;
  const RectangleType rect = get_screen_rect(res.entity.asE());
  const auto off_at = [&](size_t i, float extent) {
    if (!use_offset || off.size() <= i - 1 || off[i - 1] == "center")
      return extent * 0.5f;
    return static_cast<float>(std::atof(off[i - 1].c_str()));
  };
  r.point = Position{rect.x + off_at(1, rect.width),
                     rect.y + off_at(2, rect.height)};
  return r;
}
template <typename InputAction>
std::optional<Position> find_component_center(const std::string &name) {
  auto res = resolve_ui_single(name, -1, UIMatchKind::DebugName,
                               UIVisibility::Clickable);
  if (!res.entity) return std::nullopt;
  return visible_center(res.entity.asE());
}
template <typename InputAction>
std::optional<Position> find_component_with_text(const std::string &text) {
  auto res = resolve_ui_single(text, -1, UIMatchKind::TextSubstring,
                               UIVisibility::Clickable);
  if (!res.entity) return std::nullopt;
  return visible_center(res.entity.asE());
}
template <typename InputAction>
struct HandleClickUICommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("click_ui"))
      return;
    std::string scope_name, scope_err;
    auto pos = strip_trailing_scope(cmd, 0, 1, scope_name, scope_err);
    if (!scope_err.empty()) { cmd.fail(scope_err); return; }
    if (pos.empty()) { cmd.fail("click_ui requires component name"); return; }
    EntityID scope = -1;
    if (!scope_or_done(cmd, "click_ui", scope_name, false, scope)) return;
    if (render_checkpoint_pending(cmd)) return;
    auto res = resolve_ui_single(pos[0], scope, UIMatchKind::DebugName,
                                 UIVisibility::Clickable);
    if (!res.ambiguous.empty()) { cmd.fail(res.ambiguous); return; }
    if (!res.entity) {
      cmd.fail(std::format("UI component not found: {}", pos[0]));
      return;
    }
    auto centre = visible_center(res.entity.asE());
    test_input::simulate_click(centre->x, centre->y);
    cmd.consume();
  }
};

// A context menu is opened by name in the app and could only be opened by
// coordinate in a test, which goes stale the moment the layout moves.
template <typename InputAction>
struct HandleRightClickUICommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("right_click_ui"))
      return;
    std::string scope_name, scope_err;
    auto pos = strip_trailing_scope(cmd, 0, 1, scope_name, scope_err);
    if (!scope_err.empty()) { cmd.fail(scope_err); return; }
    if (pos.empty()) { cmd.fail("right_click_ui requires component name"); return; }
    EntityID scope = -1;
    if (!scope_or_done(cmd, "right_click_ui", scope_name, false, scope))
      return;
    if (render_checkpoint_pending(cmd)) return;
    auto res = resolve_ui_single(pos[0], scope, UIMatchKind::DebugName,
                                 UIVisibility::Clickable);
    if (!res.ambiguous.empty()) { cmd.fail(res.ambiguous); return; }
    if (!res.entity) {
      cmd.fail(std::format("UI component not found: {}", pos[0]));
      return;
    }
    auto centre = visible_center(res.entity.asE());
    test_input::simulate_right_click(centre->x, centre->y);
    cmd.consume();
  }
};

template <typename InputAction>
struct HandleRightClickTextCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("right_click_text"))
      return;
    std::string scope_name, scope_err;
    auto pos = strip_trailing_scope(cmd, 0, 1, scope_name, scope_err);
    if (!scope_err.empty()) { cmd.fail(scope_err); return; }
    if (pos.empty()) { cmd.fail("right_click_text requires text"); return; }
    EntityID scope = -1;
    if (!scope_or_done(cmd, "right_click_text", scope_name, false, scope))
      return;
    if (render_checkpoint_pending(cmd)) return;
    auto res = resolve_ui_single(pos[0], scope, UIMatchKind::TextSubstring,
                                 UIVisibility::Clickable);
    if (!res.ambiguous.empty()) { cmd.fail(res.ambiguous); return; }
    if (!res.entity) {
      cmd.fail(std::format("No UI with text: {}", pos[0]));
      return;
    }
    auto centre = visible_center(res.entity.asE());
    test_input::simulate_right_click(centre->x, centre->y);
    cmd.consume();
  }
};

template <typename InputAction>
struct HandleClickTextCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("click_text"))
      return;
    std::string scope_name, scope_err;
    auto pos = strip_trailing_scope(cmd, 0, 1, scope_name, scope_err);
    if (!scope_err.empty()) { cmd.fail(scope_err); return; }
    if (pos.empty()) { cmd.fail("click_text requires text"); return; }
    EntityID scope = -1;
    if (!scope_or_done(cmd, "click_text", scope_name, false, scope)) return;
    if (render_checkpoint_pending(cmd)) return;
    auto res = resolve_ui_single(pos[0], scope, UIMatchKind::TextSubstring,
                                 UIVisibility::Clickable);
    if (!res.ambiguous.empty()) { cmd.fail(res.ambiguous); return; }
    if (!res.entity) {
      cmd.fail(std::format("No UI with text: {}", pos[0]));
      return;
    }
    auto centre = visible_center(res.entity.asE());
    test_input::simulate_click(centre->x, centre->y);
    cmd.consume();
  }
};

template <typename InputAction>
struct HandleFocusUICommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("focus_ui"))
      return;
    std::string scope_name, scope_err;
    auto pos = strip_trailing_scope(cmd, 0, 1, scope_name, scope_err);
    if (!scope_err.empty()) { cmd.fail(scope_err); return; }
    if (pos.empty()) { cmd.fail("focus_ui requires component name"); return; }
    EntityID scope = -1;
    if (!scope_or_done(cmd, "focus_ui", scope_name, false, scope)) return;
    if (render_checkpoint_pending(cmd)) return;
    auto res = resolve_ui_single(pos[0], scope, UIMatchKind::DebugName,
                                 UIVisibility::Rendered);
    if (!res.ambiguous.empty()) { cmd.fail(res.ambiguous); return; }
    if (!res.entity) {
      cmd.fail(std::format("UI component not found: {}", pos[0]));
      return;
    }
    Entity &entity = res.entity.asE();
    auto &cmp = entity.get<ui::UIComponent>();
    auto *ctx = EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();
    if (ctx) {
      EntityID focus_target = cmp.id;
      for (int child_id : cmp.children) {
        auto child_opt = ui::UICollectionHolder::getEntityForID(child_id);
        if (child_opt.valid() && child_opt.asE().template has<ui::InFocusCluster>()) {
          focus_target = child_id;
        }
      }
      ctx->set_focus(focus_target);
      cmd.consume();
      return;
    }
    cmd.fail(std::format("UI component not found: {}", pos[0]));
  }
};

// Handle 'tab' - simulates Tab key press
struct HandleTabCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("tab"))
      return;

    test_input::push_key(keys::TAB);
    cmd.consume();
  }
};

// Handle 'shift_tab' - simulates Shift+Tab for reverse tabbing
//
// Uses set_key_held (not set_key_down) for LEFT_SHIFT so that the modifier
// appears as "held" in the InputCollector's down-list (all_actions) but NOT
// as "pressed" in inputs_pressed. This prevents WidgetMod from overwriting
// WidgetNext in UIContext::last_action, which would break process_tabbing's
// pressed(WidgetNext) check.
struct HandleShiftTabCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("shift_tab"))
      return;

    input_injector::set_key_held(keys::LEFT_SHIFT);
    test_input::push_key(keys::TAB);
    shift_tab_detail::release_countdown = 3;
    cmd.consume();
  }
};

// Release shift key after shift_tab countdown expires
struct HandleShiftTabRelease : System<> {
  bool should_iterate() const override { return false; }
  virtual void once(float) override {
    using namespace shift_tab_detail;
    if (release_countdown > 0) {
      release_countdown--;
      if (release_countdown == 0) {
        input_injector::set_key_up(keys::LEFT_SHIFT);
      }
    }
  }
};

// Handle 'enter' - simulates Enter key press (activate focused element)
struct HandleEnterCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("enter"))
      return;

    test_input::push_key(keys::ENTER);
    cmd.consume();
  }
};

// Handle 'escape' - simulates Escape key press
struct HandleEscapeCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("escape"))
      return;

    test_input::push_key(keys::ESCAPE);
    cmd.consume();
  }
};

// Handle 'arrow direction' - simulates arrow key
struct HandleArrowCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("arrow"))
      return;
    if (!cmd.has_args(1)) {
      cmd.fail("arrow requires direction (up/down/left/right)");
      return;
    }

    const auto &dir = cmd.arg(0);
    int key = 0;
    if (dir == "up")
      key = keys::UP;
    else if (dir == "down")
      key = keys::DOWN;
    else if (dir == "left")
      key = keys::LEFT;
    else if (dir == "right")
      key = keys::RIGHT;
    else {
      cmd.fail(std::format("Invalid arrow direction: {}", dir));
      return;
    }

    test_input::push_key(key);
    cmd.consume();
  }
};

template <typename InputAction>
struct HandleExpectFocusedCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("expect_focused"))
      return;
    std::string scope_name, scope_err;
    auto pos = strip_trailing_scope(cmd, 0, 1, scope_name, scope_err);
    if (!scope_err.empty()) { cmd.fail(scope_err); return; }
    if (pos.empty()) { cmd.fail("expect_focused requires component name"); return; }
    auto *ctx = EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();
    if (!ctx) { cmd.fail("UIContext not found"); return; }
    EntityID scope = -1;
    if (!scope_or_done(cmd, "expect_focused", scope_name, true, scope))
      return;
    auto res = resolve_ui_single(pos[0], scope, UIMatchKind::DebugName,
                                 UIVisibility::Any);
    if (!res.ambiguous.empty()) { cmd.fail(res.ambiguous); return; }
    if (!res.entity) {
      cmd.retry_with(std::format("UI component not found: {}", pos[0]));
      return;
    }
    Entity &entity = res.entity.asE();
    auto &cmp = entity.get<ui::UIComponent>();
    // A tray child carries the ring while its widget holds focus, and both
    // names are honest answers to "what's focused".
    if (ctx->has_focus(cmp.id) || ctx->visual_focus_id == cmp.id) {
      cmd.consume();
      return;
    }
    for (int child_id : cmp.children) {
      auto child_opt = ui::UICollectionHolder::getEntityForID(child_id);
      if (child_opt.valid() &&
          child_opt.asE().template has<ui::InFocusCluster>() &&
          ctx->has_focus(child_id)) {
        cmd.consume();
        return;
      }
    }
    std::string holder = "nothing";
    if (ctx->focus_id != ctx->ROOT) {
      auto opt = ui::UICollectionHolder::getEntityForID(ctx->focus_id);
      holder = (opt.valid() && opt.asE().template has<ui::UIComponentDebug>())
                   ? opt.asE().template get<ui::UIComponentDebug>().name()
                   : std::format("entity {}", ctx->focus_id);
    }
    cmd.retry_with(std::format("'{}' is not focused, '{}' is. Focus set by {}",
                               pos[0], holder, ctx->focus_origin()));
  }
};

// Forward declarations: defined with the other scope helpers below.
inline bool is_within_scope(const Entity &entity, EntityID scope);
inline bool is_partially_visible(const Entity &entity);

// Handle 'expect_no_focus' - asserts nothing holds keyboard focus.
template <typename InputAction>
struct HandleExpectNoFocusCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("expect_no_focus"))
      return;
    auto *ctx = EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();
    if (!ctx) {
      cmd.fail("UIContext not found");
      return;
    }
    if (ctx->focus_id == ctx->ROOT) {
      cmd.consume();
      return;
    }
    std::string holder = std::format("entity {}", ctx->focus_id);
    auto opt = ui::UICollectionHolder::getEntityForID(ctx->focus_id);
    if (opt.valid() && opt.asE().template has<ui::UIComponentDebug>())
      holder = opt.asE().template get<ui::UIComponentDebug>().name();
    cmd.retry_with(std::format("'{}' is focused, expected none", holder));
  }
};

template <typename InputAction>
struct HandleExpectHoveredCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("expect_hovered"))
      return;
    std::string scope_name, scope_err;
    auto pos = strip_trailing_scope(cmd, 0, 1, scope_name, scope_err);
    if (!scope_err.empty()) { cmd.fail(scope_err); return; }
    if (pos.empty()) { cmd.fail("expect_hovered requires component name"); return; }
    auto *ctx = EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();
    if (!ctx) { cmd.fail("UIContext not found"); return; }
    EntityID scope = -1;
    if (!scope_or_done(cmd, "expect_hovered", scope_name, true, scope))
      return;
    auto res = resolve_ui_single(pos[0], scope, UIMatchKind::DebugName,
                                 UIVisibility::Any);
    if (!res.ambiguous.empty()) { cmd.fail(res.ambiguous); return; }
    if (!res.entity) {
      cmd.retry_with(std::format("UI component not found: {}", pos[0]));
      return;
    }
    if (ctx->is_hot(res.entity->id)) {
      cmd.consume();
    } else {
      cmd.retry_with(std::format("'{}' is not hovered", pos[0]));
    }
  }
};

// exact label, but only if the click would land on it. click_text clicks the
// first substring match at its centre without checking what is on top, so a
// click that hit a modal or a covering element still passed. This one
// resolves the hit target the way a real click would (same ResolveHitTarget
// walk, including modal gates) and retries while a different element covers
// the centre.
template <typename InputAction>
struct HandleClickLabelCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("click_label"))
      return;
    if (!cmd.has_args(1)) { cmd.fail("click_label requires text"); return; }
    if (render_checkpoint_pending(cmd)) return;
    const std::string &text = cmd.arg(0);
    // Preserve main's click_label contract on top of the unified resolver:
    // in= (and the PR's under= alias) may appear anywhere after the text,
    // and any other trailing argument fails loudly instead of being ignored.
    std::string scope_name, scope_err;
    auto extra = split_scope_props(cmd, 1, scope_name, scope_err);
    if (!scope_err.empty()) { cmd.fail(scope_err); return; }
    if (!extra.empty()) {
      cmd.fail(std::format("click_label: unexpected argument '{}'", extra[0]));
      return;
    }
    EntityID scope = -1;
    if (!scope_or_done(cmd, "click_label", scope_name, true, scope)) return;
    auto res = resolve_ui_single(text, scope, UIMatchKind::TextExact,
                                 UIVisibility::Rendered);
    if (!res.ambiguous.empty()) { cmd.fail(res.ambiguous); return; }
    if (!res.entity) {
      cmd.retry_with(std::format("No UI with text: {}", text));
      return;
    }
    Entity &target = res.entity.asE();
    if (!target.has_any<ui::HasClickListener, ui::HasDragListener>()) {
      cmd.fail(std::format("click_label \"{}\": element has no click listener", text));
      return;
    }
    auto *ctx = EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();
    if (!ctx) { cmd.fail("UIContext not found"); return; }
    const auto rect = get_screen_rect(target);
    const Vector2Type centre{rect.x + rect.width / 2, rect.y + rect.height / 2};
    const auto saved_pos = ctx->mouse.pos;
    const EntityID saved_hot = ctx->hot_id;
    ctx->mouse.pos = centre;
    ui::ResolveHitTarget<InputAction> resolver;
    resolver.context = ctx;
    resolver.resolve();
    const EntityID winner = ctx->hot_id;
    ctx->mouse.pos = saved_pos;
    ctx->hot_id = saved_hot;
    if (winner == target.id) {
      test_input::simulate_click(centre.x, centre.y);
      cmd.consume();
      return;
    }
    if (winner == ctx->ROOT) {
      cmd.retry_with(std::format("click_label \"{}\": nothing hit-testable at its centre", text));
      return;
    }
    std::string cover = std::format("entity {}", winner);
    auto cover_opt = ui::UICollectionHolder::getEntityForID(winner);
    if (cover_opt.valid() && cover_opt.asE().template has<ui::UIComponentDebug>())
      cover = cover_opt.asE().template get<ui::UIComponentDebug>().name();
    cmd.retry_with(std::format("click_label \"{}\": centre is covered by '{}'", text, cover));
  }
};

template <typename InputAction>
struct HandleClickButtonCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("click_button"))
      return;
    std::string scope_name, scope_err;
    auto pos = strip_trailing_scope(cmd, 0, 1, scope_name, scope_err);
    if (!scope_err.empty()) { cmd.fail(scope_err); return; }
    if (pos.empty()) { cmd.fail("click_button requires button text"); return; }
    EntityID scope = -1;
    if (!scope_or_done(cmd, "click_button", scope_name, false, scope)) return;
    if (render_checkpoint_pending(cmd)) return;
    auto res = resolve_ui_single(
        pos[0], scope, UIMatchKind::TextSubstring, UIVisibility::Rendered,
        [](Entity &e) { return e.has<ui::HasClickListener>(); });
    if (!res.ambiguous.empty()) { cmd.fail(res.ambiguous); return; }
    if (!res.entity) {
      cmd.fail(std::format("Button not found: {}", pos[0]));
      return;
    }
    auto rect = get_screen_rect(res.entity.asE());
    test_input::simulate_click(rect.x + rect.width / 2,
                               rect.y + rect.height / 2);
    cmd.consume();
  }
};

template <typename InputAction>
struct HandleToggleCheckboxCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("toggle_checkbox"))
      return;
    std::string scope_name, scope_err;
    auto pos = strip_trailing_scope(cmd, 0, 1, scope_name, scope_err);
    if (!scope_err.empty()) { cmd.fail(scope_err); return; }
    if (pos.empty()) { cmd.fail("toggle_checkbox requires name"); return; }
    EntityID scope = -1;
    if (!scope_or_done(cmd, "toggle_checkbox", scope_name, false, scope))
      return;
    if (render_checkpoint_pending(cmd)) return;
    auto res = resolve_ui_single(
        pos[0], scope, UIMatchKind::DebugName, UIVisibility::Rendered,
        [](Entity &e) { return e.has<ui::HasCheckboxState>(); });
    if (!res.ambiguous.empty()) { cmd.fail(res.ambiguous); return; }
    if (!res.entity) {
      cmd.fail(std::format("Checkbox not found: {}", pos[0]));
      return;
    }
    auto rect = get_screen_rect(res.entity.asE());
    test_input::simulate_click(rect.x + rect.width / 2,
                               rect.y + rect.height / 2);
    cmd.consume();
  }
};

// slider() puts the caller's name on the outer entity and the state on a
// child, so no entity has both. Find the state under the named widget.
template <typename StateT>
inline OptEntity find_state_under(Entity &named) {
  if (named.has<StateT>())
    return OptEntity{named};
  if (!named.has<ui::UIComponent>())
    return {};
  for (EntityID child_id : named.get<ui::UIComponent>().children) {
    OptEntity child = ui::UICollectionHolder::getEntityForID(child_id);
    if (!child.valid())
      continue;
    if (OptEntity found = find_state_under<StateT>(child.asE()); found.valid())
      return found;
  }
  return {};
}

// set_slider: press the handle centre, move to the target, release.
template <typename InputAction>
struct HandleSetSliderCommand : System<PendingE2ECommand> {
  int phase = 0; // 0=press, 1=move, 2=release
  int owner_line = -1;
  float target_x = 0.f;
  float target_y = 0.f;

  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("set_slider"))
      return;
    std::string scope_name, scope_err;
    auto pos = strip_trailing_scope(cmd, 0, 2, scope_name, scope_err);
    if (!scope_err.empty()) { cmd.fail(scope_err); return; }
    if (pos.size() < 2) { cmd.fail("set_slider requires name and value"); return; }
    float value = 0.f;
    try {
      value = std::stof(pos[1]);
    } catch (...) {
      cmd.fail(std::format("Invalid slider value: {}", pos[1]));
      return;
    }
    if (render_checkpoint_pending(cmd)) return;

    if (owner_line != cmd.line_number) {
      owner_line = cmd.line_number;
      phase = 0;
    }

    if (phase == 1) {
      test_input::set_mouse_position(target_x, target_y);
      phase = 2;
      cmd.retry();
      return;
    }
    if (phase == 2) {
      test_input::simulate_mouse_release();
      phase = 0;
      cmd.consume();
      return;
    }

    EntityID scope = -1;
    if (!scope_or_done(cmd, "set_slider", scope_name, false, scope)) return;
    auto res = resolve_ui_single(
        pos[0], scope, UIMatchKind::DebugName, UIVisibility::Rendered,
        [](Entity &e) {
          return find_state_under<ui::HasSliderState>(e).valid();
        });
    if (!res.ambiguous.empty()) { cmd.fail(res.ambiguous); return; }
    if (!res.entity) {
      cmd.fail(std::format("Slider not found: {}", pos[0]));
      return;
    }
    OptEntity target = find_state_under<ui::HasSliderState>(res.entity.asE());
    Entity &entity = target.asE();
    auto rect = get_screen_rect(entity);
    const float pct = std::clamp(value, 0.f, 1.f);
    const float current =
        std::clamp(entity.get<ui::HasSliderState>().value, 0.f, 1.f);
    const float handle_w = rect.width * 0.25f;
    const float travel = rect.width - handle_w;
    const float grab_x = rect.x + handle_w * 0.5f + current * travel;
    target_x = std::min(rect.x + handle_w * 0.5f + pct * travel,
                        rect.x + rect.width - 0.5f);
    target_y = rect.y + rect.height / 2;
    press_mouse_at(grab_x, target_y);
    phase = 1;
    cmd.retry();
  }
};

template <typename InputAction>
struct HandleSelectDropdownCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("select_dropdown"))
      return;
    std::string scope_name, scope_err;
    auto pos = strip_trailing_scope(cmd, 0, 2, scope_name, scope_err);
    if (!scope_err.empty()) { cmd.fail(scope_err); return; }
    if (pos.size() < 2) { cmd.fail("select_dropdown requires name and option"); return; }
    EntityID scope = -1;
    if (!scope_or_done(cmd, "select_dropdown", scope_name, false, scope))
      return;
    if (render_checkpoint_pending(cmd)) return;
    auto res = resolve_ui_single(
        pos[0], scope, UIMatchKind::DebugName, UIVisibility::Rendered,
        [](Entity &e) { return e.has<ui::HasDropdownState>(); });
    if (!res.ambiguous.empty()) { cmd.fail(res.ambiguous); return; }
    if (!res.entity) {
      cmd.fail(std::format("Dropdown not found: {}", pos[0]));
      return;
    }
    auto rect = get_screen_rect(res.entity.asE());
    test_input::simulate_click(rect.x + rect.width / 2,
                               rect.y + rect.height / 2);
    cmd.consume();
  }
};

template <typename InputAction>
struct HandleExpectCheckboxCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("expect_checkbox"))
      return;
    std::string scope_name, scope_err;
    auto pos = strip_trailing_scope(cmd, 0, 2, scope_name, scope_err);
    if (!scope_err.empty()) { cmd.fail(scope_err); return; }
    if (pos.size() < 2) { cmd.fail("expect_checkbox requires name and state"); return; }
    bool expected =
        pos[1] == "true" || pos[1] == "checked" || pos[1] == "1";
    EntityID scope = -1;
    if (!scope_or_done(cmd, "expect_checkbox", scope_name, true, scope))
      return;
    auto res = resolve_ui_single(
        pos[0], scope, UIMatchKind::DebugName, UIVisibility::Any,
        [](Entity &e) { return e.has<ui::HasCheckboxState>(); });
    if (!res.ambiguous.empty()) { cmd.fail(res.ambiguous); return; }
    if (!res.entity) {
      cmd.retry_with(std::format("Checkbox not found: {}", pos[0]));
      return;
    }
    auto &checkbox = res.entity->template get<ui::HasCheckboxState>();
    if (checkbox.on == expected) {
      cmd.consume();
    } else {
      cmd.retry_with(std::format("Checkbox '{}' is {}, expected {}", pos[0],
                                 checkbox.on ? "checked" : "unchecked",
                                 pos[1]));
    }
  }
};

template <typename InputAction>
struct HandleExpectAccessibleCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("expect_accessible")) return;
    if (!cmd.has_args(1)) {
      cmd.fail("expect_accessible requires a name or name=<accessible name>");
      return;
    }
    std::map<std::string, std::string> want;
    size_t first_prop = 0;
    std::string debug_name;
    if (cmd.arg(0).find('=') == std::string::npos) {
      debug_name = cmd.arg(0);
      first_prop = 1;
    }
    for (size_t i = first_prop; i < cmd.args.size(); ++i) {
      const std::string &raw = cmd.arg(i);
      auto eq = raw.find('=');
      if (eq == std::string::npos || eq == 0) {
        cmd.fail(std::format("expect_accessible: expected prop=value, got '{}'",
                             raw));
        return;
      }
      want[raw.substr(0, eq)] = raw.substr(eq + 1);
    }
    if (!debug_name.empty() && want.empty()) want["name"] = debug_name;
    auto query = ui_query()
                     .whereHasComponent<ui::UIComponent>()
                     .whereHasComponent<ui::HasAccessibility>()
                     .whereLambda([&](const Entity &e) {
                       if (!e.get<ui::UIComponent>().was_rendered_to_screen)
                         return false;
                       if (!debug_name.empty())
                         return e.has<ui::UIComponentDebug>() &&
                                e.get<ui::UIComponentDebug>().name() ==
                                    debug_name;
                       auto it = want.find("name");
                       return it == want.end() ||
                              e.get<ui::HasAccessibility>().name == it->second;
                     })
                     .first();
    for (Entity &entity : query.gen()) {
      auto &a = entity.get<ui::HasAccessibility>();
      for (auto &[prop, expected] : want) {
        std::string actual;
        if (prop == "name") actual = a.name;
        else if (prop == "role") actual = ui::accessible_role_name(a.role);
        else if (prop == "value") actual = a.value;
        else if (prop == "description") actual = a.description;
        else {
          cmd.fail(std::format("expect_accessible: unknown prop '{}'", prop));
          return;
        }
        if (actual != expected) {
          cmd.retry_with(std::format(
              "expect_accessible {}={} but got {} (role={} name=\"{}\" "
              "value=\"{}\")",
              prop, expected, actual, ui::accessible_role_name(a.role),
              a.name, a.value));
          return;
        }
      }
      cmd.consume();
      return;
    }
    cmd.retry_with(std::format("expect_accessible: no element found for '{}'",
                               debug_name.empty() ? want["name"] : debug_name));
  }
};

// Handle 'expect_slider name value [tolerance]' - asserts slider value
template <typename InputAction>
struct HandleExpectSliderCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("expect_slider"))
      return;
    std::string scope_name, scope_err;
    auto pos = strip_trailing_scope(cmd, 0, 2, scope_name, scope_err);
    if (!scope_err.empty()) { cmd.fail(scope_err); return; }
    if (pos.size() < 2) { cmd.fail("expect_slider requires name and value"); return; }
    float expected = 0.f;
    try {
      expected = std::stof(pos[1]);
    } catch (...) {
      cmd.fail(std::format("Invalid slider value: {}", pos[1]));
      return;
    }
    float tolerance = 0.01f;
    if (pos.size() > 2) {
      try {
        tolerance = std::stof(pos[2]);
      } catch (...) {
      }
    }
    EntityID scope = -1;
    if (!scope_or_done(cmd, "expect_slider", scope_name, true, scope)) return;
    auto res = resolve_ui_single(
        pos[0], scope, UIMatchKind::DebugName, UIVisibility::Any,
        [](Entity &e) {
          return find_state_under<ui::HasSliderState>(e).valid();
        });
    if (!res.ambiguous.empty()) { cmd.fail(res.ambiguous); return; }
    if (!res.entity) {
      cmd.retry_with(std::format("Slider not found: {}", pos[0]));
      return;
    }
    OptEntity target = find_state_under<ui::HasSliderState>(res.entity.asE());
    auto &slider = target.asE().get<ui::HasSliderState>();
    if (std::abs(slider.value - expected) <= tolerance) {
      cmd.consume();
    } else {
      cmd.retry_with(std::format("Slider '{}' is {}, expected {}", pos[0],
                                 slider.value, expected));
    }
  }
};

// Handle 'action ActionName' - triggers a semantic input action
// Example: action WidgetLeft, action TextBackspace, action WidgetPress
template <typename InputAction>
struct HandleActionCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("action"))
      return;
    if (!cmd.has_args(1)) {
      cmd.fail("action requires action name");
      return;
    }

    auto *ctx = EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();
    if (!ctx) {
      cmd.fail("UIContext not found");
      return;
    }

    // Parse action name using magic_enum
    auto action = magic_enum::enum_cast<InputAction>(cmd.arg(0));
    if (!action) {
      cmd.fail(std::format("Unknown action: {}. Valid actions: {}, ...",
                           cmd.arg(0),
                           magic_enum::enum_names<InputAction>()[0]));
      return;
    }

    ctx->defer([ctx, action = *action] { ctx->last_action = action; });
    cmd.consume();
  }
};

// Handle 'hold ActionName' - holds an action down (sets in bitset)
template <typename InputAction>
struct HandleHoldActionCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("hold"))
      return;
    if (!cmd.has_args(1)) {
      cmd.fail("hold requires action name");
      return;
    }

    auto *ctx = EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();
    if (!ctx) {
      cmd.fail("UIContext not found");
      return;
    }

    auto action = magic_enum::enum_cast<InputAction>(cmd.arg(0));
    if (!action) {
      cmd.fail(std::format("Unknown action: {}", cmd.arg(0)));
      return;
    }

    auto idx = magic_enum::enum_index(*action);
    if (idx) {
      ctx->all_actions[*idx] = true;
    }
    cmd.consume();
  }
};

// Handle 'release ActionName' - releases a held action
template <typename InputAction>
struct HandleReleaseActionCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("release"))
      return;
    if (!cmd.has_args(1)) {
      cmd.fail("release requires action name");
      return;
    }

    auto *ctx = EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();
    if (!ctx) {
      cmd.fail("UIContext not found");
      return;
    }

    auto action = magic_enum::enum_cast<InputAction>(cmd.arg(0));
    if (!action) {
      cmd.fail(std::format("Unknown action: {}", cmd.arg(0)));
      return;
    }

    auto idx = magic_enum::enum_index(*action);
    if (idx) {
      ctx->all_actions[*idx] = false;
    }
    cmd.consume();
  }
};

template <typename InputAction>
struct HandleExpectInputTextCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("expect_input_text"))
      return;
    std::string scope_name, scope_err;
    auto pos = strip_trailing_scope(cmd, 0, 2, scope_name, scope_err);
    if (!scope_err.empty()) { cmd.fail(scope_err); return; }
    if (pos.size() < 2) {
      cmd.fail("expect_input_text requires component name and expected text");
      return;
    }
    EntityID scope = -1;
    if (!scope_or_done(cmd, "expect_input_text", scope_name, true, scope))
      return;
    auto res = resolve_ui_single(
        pos[0], scope, UIMatchKind::DebugName, UIVisibility::Any,
        [](Entity &e) {
          return e.has<text_input::HasTextInputState>() ||
                 e.has<text_input::HasTextAreaState>();
        });
    if (!res.ambiguous.empty()) { cmd.fail(res.ambiguous); return; }
    if (!res.entity) {
      cmd.retry_with(std::format("Text input not found: {}", pos[0]));
      return;
    }
    Entity &entity = res.entity.asE();
    const std::string actual =
        entity.has<text_input::HasTextInputState>()
            ? entity.get<text_input::HasTextInputState>().text()
            : entity.get<text_input::HasTextAreaState>().text();
    if (actual == pos[1]) {
      cmd.consume();
    } else {
      cmd.retry_with(std::format(
          "Input '{}' text is \"{}\", expected \"{}\"", pos[0], actual, pos[1]));
    }
  }
};

// than which byte offsets. Offsets from a click depend on font metrics, so an
// offset assertion on a clicked selection is really an assertion about the
// font; this one says "double clicking there selected that word" and stays
// true whatever the face measures.
template <typename InputAction>
struct HandleExpectSelectedTextCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("expect_selected_text"))
      return;
    std::string scope_name, scope_err;
    auto pos = strip_trailing_scope(cmd, 0, 2, scope_name, scope_err);
    if (!scope_err.empty()) { cmd.fail(scope_err); return; }
    if (pos.size() < 2) {
      cmd.fail("expect_selected_text requires name and expected text");
      return;
    }
    EntityID scope = -1;
    if (!scope_or_done(cmd, "expect_selected_text", scope_name, true, scope))
      return;
    auto res = resolve_ui_single(
        pos[0], scope, UIMatchKind::DebugName, UIVisibility::Any,
        [](Entity &e) {
          return e.has<text_input::HasTextInputState>() ||
                 e.has<text_input::HasTextAreaState>();
        });
    if (!res.ambiguous.empty()) { cmd.fail(res.ambiguous); return; }
    if (!res.entity) {
      cmd.retry_with(std::format("Text field not found: {}", pos[0]));
      return;
    }
    Entity &entity = res.entity.asE();
    const std::string got =
        entity.has<text_input::HasTextAreaState>()
            ? entity.get<text_input::HasTextAreaState>().selected_text()
            : entity.get<text_input::HasTextInputState>().selected_text();
    if (got == pos[1]) {
      cmd.consume();
    } else {
      cmd.retry_with(std::format("'{}' has \"{}\" selected, expected \"{}\"",
                                 pos[0], got, pos[1]));
    }
  }
};

// Handle 'expect_clipboard "expected"' - asserts the clipboard contents.
// Reads whatever clipboard::get_text() returns (test provider when one is
// installed, otherwise the backend clipboard), so Copy paths are assertable
// without leaving the runner.
struct HandleExpectClipboardCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("expect_clipboard")) return;
    if (!cmd.has_args(1)) {
      cmd.fail("expect_clipboard requires expected text");
      return;
    }
    const std::string actual = clipboard::get_text();
    if (actual == cmd.arg(0)) {
      cmd.consume();
      return;
    }
    cmd.retry_with(std::format("clipboard is \"{}\", expected \"{}\"", actual, cmd.arg(0)));
  }
};

// Clear a field's multi-click bookkeeping so the next click starts a new
// gesture rather than extending the last one.
inline void reset_multi_click(const std::string &name) {
  auto query = ui_query()
                   .whereHasComponent<ui::UIComponentDebug>()
                   .whereLambda([&](const Entity &e) {
                     return e.get<ui::UIComponentDebug>().name() == name &&
                            (e.has<text_input::HasTextInputState>() ||
                             e.has<text_input::HasTextAreaState>());
                   })
                   .first();
  for (Entity &e : query.gen()) {
    if (e.has<text_input::HasTextAreaState>()) {
      auto &s = e.get<text_input::HasTextAreaState>();
      s.click_count = 0;
      s.last_click_time = -1.f;
    } else {
      auto &s = e.get<text_input::HasTextInputState>();
      s.click_count = 0;
      s.last_click_time = -1.f;
    }
  }
}

//
// Clicking a named element at an offset rather than at raw screen coordinates:
// a layout change then retargets the click instead of silently landing on
// empty space. dx/dy are from the element's top left; omitted means centre.

namespace multi_click_ui_detail {
inline int phase = 0;
inline float x = 0.f, y = 0.f;
inline void reset() {
  phase = 0;
  x = y = 0.f;
}
} // namespace multi_click_ui_detail

template <typename InputAction, int Clicks>
struct HandleMultiClickUICommand : System<PendingE2ECommand> {
  static constexpr const char *name_for() {
    return Clicks == 3 ? "triple_click_ui" : "double_click_ui";
  }

  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is(name_for()))
      return;
    std::string scope_name, scope_err;
    auto pos = strip_trailing_scope(cmd, 0, 1, scope_name, scope_err);
    if (!scope_err.empty()) { cmd.fail(scope_err); return; }
    if (pos.empty()) {
      cmd.fail(std::format("{} requires a component name", name_for()));
      return;
    }
    using namespace multi_click_ui_detail;

    if (phase == 0) {
      EntityID scope = -1;
      if (!scope_or_done(cmd, name_for(), scope_name, false, scope)) return;
      std::vector<std::string> off(pos.begin() + 1, pos.end());
      auto r = element_point(pos[0], off, true, scope);
      if (!r.error.empty()) { cmd.fail(r.error); return; }
      if (!r.point) {
        cmd.fail(std::format("UI component not found: {}", pos[0]));
        return;
      }
      x = r.point->x;
      y = r.point->y;
      reset_multi_click(pos[0]);
    }

    // Each click needs the previous one's auto-release to land first, so the
    // clicks sit on every third phase.
    if (phase % 3 == 0 && phase / 3 < Clicks)
      test_input::simulate_click(x, y);
    phase++;
    if (phase / 3 >= Clicks && phase % 3 == 0) {
      phase = 0;
      cmd.consume();
    } else {
      cmd.retry();
    }
  }
};

struct HandlePointerUICommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() ||
        (!cmd.is("mouse_down_ui") && !cmd.is("mouse_move_ui") &&
         !cmd.is("scroll_wheel_ui")))
      return;
    const bool wheel = cmd.is("scroll_wheel_ui");
    std::string scope_name, scope_err;
    auto pos = strip_trailing_scope(cmd, 0, wheel ? 3 : 1, scope_name, scope_err);
    if (!scope_err.empty()) { cmd.fail(scope_err); return; }
    if (pos.size() < (wheel ? 3u : 1u)) {
      cmd.fail(wheel ? "scroll_wheel_ui requires a name and dx dy"
                     : std::format("{} requires a component name", cmd.name));
      return;
    }
    EntityID scope = -1;
    if (!scope_or_done(cmd, cmd.name, scope_name, false, scope)) return;
    std::vector<std::string> off(pos.begin() + 1, pos.end());
    auto r = element_point(pos[0], off, !wheel, scope);
    if (!r.error.empty()) { cmd.fail(r.error); return; }
    if (!r.point) {
      cmd.fail(std::format("UI component not found: {}", pos[0]));
      return;
    }
    if (cmd.is("mouse_down_ui")) {
      press_mouse_at(r.point->x, r.point->y);
    } else {
      test_input::set_mouse_position(r.point->x, r.point->y);
      if (wheel) {
        float dx = 0.f, dy = 0.f;
        try {
          dx = std::stof(pos[1]);
          dy = std::stof(pos[2]);
        } catch (...) {
        }
        input_injector::set_mouse_wheel(dx, dy);
      }
    }
    cmd.consume();
  }
};

template <typename InputAction>
struct HandleExpectInputSelectionCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("expect_input_selection"))
      return;
    std::string scope_name, scope_err;
    auto pos = strip_trailing_scope(cmd, 0, 3, scope_name, scope_err);
    if (!scope_err.empty()) { cmd.fail(scope_err); return; }
    if (pos.size() < 3) {
      cmd.fail(
          "expect_input_selection requires name, start, and end positions");
      return;
    }
    int expected_start = 0, expected_end = 0;
    try {
      expected_start = std::stoi(pos[1]);
      expected_end = std::stoi(pos[2]);
    } catch (...) {
      cmd.fail("expect_input_selection: start and end must be integers");
      return;
    }
    EntityID scope = -1;
    if (!scope_or_done(cmd, "expect_input_selection", scope_name, true, scope))
      return;
    auto res = resolve_ui_single(
        pos[0], scope, UIMatchKind::DebugName, UIVisibility::Any,
        [](Entity &e) {
          return e.has<text_input::HasTextInputState>() ||
                 e.has<text_input::HasTextAreaState>();
        });
    if (!res.ambiguous.empty()) { cmd.fail(res.ambiguous); return; }
    if (!res.entity) {
      cmd.retry_with(std::format("Text input not found: {}", pos[0]));
      return;
    }
    Entity &entity = res.entity.asE();
    const bool multiline = entity.has<text_input::HasTextAreaState>();
    const auto sel_start =
        multiline
            ? entity.get<text_input::HasTextAreaState>().selection_start()
            : entity.get<text_input::HasTextInputState>().selection_start();
    const auto sel_end =
        multiline
            ? entity.get<text_input::HasTextAreaState>().selection_end()
            : entity.get<text_input::HasTextInputState>().selection_end();
    auto actual_start = static_cast<int>(sel_start);
    auto actual_end = static_cast<int>(sel_end);
    if (actual_start == expected_start && actual_end == expected_end) {
      cmd.consume();
    } else {
      cmd.retry_with(std::format(
          "Input '{}' selection is [{}, {}), expected [{}, {})", pos[0],
          actual_start, actual_end, expected_start, expected_end));
    }
  }
};

// ============================================================================
// dump_ui command - XML tree dump of rendered UI hierarchy
// ============================================================================

inline std::string xml_escape(const std::string &s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    switch (c) {
    case '&': out += "&amp;"; break;
    case '<': out += "&lt;"; break;
    case '>': out += "&gt;"; break;
    case '"': out += "&quot;"; break;
    default: out += c; break;
    }
  }
  return out;
}

inline std::string truncate_text(const std::string &s, size_t max_len = 80) {
  if (s.size() <= max_len) return s;
  return s.substr(0, max_len) + "...";
}

inline std::string format_dim(float v) {
  if (std::fabs(v - std::round(v)) < 1e-4f)
    return std::format("{}", std::lroundf(v));
  std::string s = std::format("{:.5f}", v);
  s.erase(s.find_last_not_of('0') + 1, std::string::npos);
  if (!s.empty() && s.back() == '.') s.pop_back();
  return s;
}

inline void dump_ui_node(std::string &out, const Entity &entity, int depth) {
  if (depth > 64) return;

  const auto &cmp = entity.get<ui::UIComponent>();
  if (!cmp.was_rendered_to_screen) return;

  std::string indent(depth * 2, ' ');
  RectangleType rect = get_screen_rect(entity);

  out += indent + "<ui";

  if (entity.has<ui::UIComponentDebug>()) {
    const auto &dbg = entity.get<ui::UIComponentDebug>();
    if (dbg.type == ui::UIComponentDebug::Type::custom)
      out += " name=\"" + xml_escape(dbg.name_value) + "\"";
  }

  out += std::format(" x=\"{}\" y=\"{}\" w=\"{}\" h=\"{}\"",
                     format_dim(rect.x), format_dim(rect.y),
                     format_dim(rect.width), format_dim(rect.height));

  if (entity.has<ui::HasLabel>())
    out += " text=\"" + xml_escape(truncate_text(entity.get<ui::HasLabel>().label)) + "\"";

  if (entity.has<ui::HasAccessibility>()) {
    const auto &a = entity.get<ui::HasAccessibility>();
    if (a.role != ui::AccessibleRole::None)
      out += std::format(" role=\"{}\"", ui::accessible_role_name(a.role));
    if (!a.name.empty())
      out += " accessible_name=\"" + xml_escape(truncate_text(a.name)) + "\"";
    if (!a.value.empty())
      out += " accessible_value=\"" + xml_escape(truncate_text(a.value)) + "\"";
    if (!a.description.empty())
      out += " accessible_description=\"" +
             xml_escape(truncate_text(a.description)) + "\"";
  }
  const auto sides = [&](const char *attr, const auto &v) {
    const float t = v[ui::Axis::top], r = v[ui::Axis::right],
                b = v[ui::Axis::bottom], l = v[ui::Axis::left];
    if (t != 0.f || r != 0.f || b != 0.f || l != 0.f)
      out += std::format(" {}=\"{} {} {} {}\"", attr, t, r, b, l);
  };
  sides("padding", cmp.computed_padd);
  sides("margin", cmp.computed_margin);
  if (cmp.gap != 0.f)
    out += std::format(" gap=\"{}\"", cmp.gap);

  if (entity.has<ui::HasScrollView>()) {
    const auto &sv = entity.get<ui::HasScrollView>();
    out += std::format(" scroll_x=\"{}\" scroll_y=\"{}\"",
                       format_dim(sv.scroll_offset.x),
                       format_dim(sv.scroll_offset.y));
  }

  if (cmp.should_hide)
    out += " hidden=\"true\"";

  std::vector<const Entity *> valid_children;
  for (EntityID child_id : cmp.children) {
    OptEntity opt = ui::UICollectionHolder::getEntityForID(child_id);
    if (!opt.valid()) continue;
    const Entity &child = opt.asE();
    if (!child.has<ui::UIComponent>()) continue;
    if (!child.get<ui::UIComponent>().was_rendered_to_screen) continue;
    valid_children.push_back(&child);
  }

  if (valid_children.empty()) {
    out += "/>\n";
  } else {
    out += ">\n";
    for (const Entity *child : valid_children)
      dump_ui_node(out, *child, depth + 1);
    out += indent + "</ui>\n";
  }
}

inline bool parse_hex_color(const std::string &s, Color &out) {
  std::string_view hex = s;
  hex.remove_prefix(!hex.empty() && hex.front() == '#');
  const char *end = hex.data() + hex.size();
  unsigned int value = 0;
  if ((hex.size() != 6 && hex.size() != 8) ||
      std::from_chars(hex.data(), end, value, 16).ptr != end)
    return false;
  const unsigned int shift = (8 - static_cast<unsigned int>(hex.size())) * 4;
  value = (value << shift) | (0xffu >> (8 - shift));
  out = Color{static_cast<unsigned char>((value >> 24) & 0xff),
              static_cast<unsigned char>((value >> 16) & 0xff),
              static_cast<unsigned char>((value >> 8) & 0xff),
              static_cast<unsigned char>(value & 0xff)};
  return true;
}

inline std::string format_hex_color(const Color &c) {
  return std::format("#{:02x}{:02x}{:02x}{:02x}", c.r, c.g, c.b, c.a);
}

inline bool is_within_scope(const Entity &entity, EntityID scope) {
  EntityID current = entity.id;
  for (int depth = 0; depth < 64 && current != -1; ++depth) {
    if (current == scope)
      return true;
    OptEntity parent = ui::UICollectionHolder::getEntityForID(current);
    if (!parent.valid() || !parent.asE().has<ui::UIComponent>())
      return false;
    current = parent.asE().get<ui::UIComponent>().parent;
  }
  return false;
}

// True when the element's rect is at least partially visible: inside the
// screen viewport and inside every clipping ancestor's rect. The rendered
// flag is not enough: visibility marking only checks dimensions, so a row
// scrolled out of its viewport still counts as rendered. Same 1px threshold
// as the visible-text registry.
inline bool is_partially_visible(const Entity &entity) {
  if (!entity.has<ui::UIComponent>()) return false;
  const RectangleType rect = entity.get<ui::UIComponent>().rect();
  if (rect.width <= 0.f || rect.height <= 0.f) return false;
  auto *pcr = EntityHelper::get_singleton_cmp<window_manager::ProvidesCurrentResolution>();
  const float vw = pcr ? static_cast<float>(pcr->width()) : 1280.f;
  const float vh = pcr ? static_cast<float>(pcr->height()) : 720.f;
  const float left = std::max(rect.x, 0.f);
  const float top = std::max(rect.y, 0.f);
  const float right = std::min(rect.x + rect.width, vw);
  const float bottom = std::min(rect.y + rect.height, vh);
  if (right - left < 1.f || bottom - top < 1.f) return false;
  const auto [has_clip, clip] = ui::detail::compute_intersected_clip_rect(entity);
  if (!has_clip) return true;
  const float cleft = std::max(rect.x, clip.x);
  const float ctop = std::max(rect.y, clip.y);
  const float cright = std::min(rect.x + rect.width, clip.x + clip.width);
  const float cbottom = std::min(rect.y + rect.height, clip.y + clip.height);
  return cright - cleft >= 1.f && cbottom - ctop >= 1.f;
}

// Parse "w=399" into {"w", "399"}, returns false if malformed
inline bool parse_prop_assertion(const std::string &arg, std::string &prop,
                                  std::string &expected) {
  auto eq = arg.find('=');
  if (eq == std::string::npos || eq == 0) return false;
  prop = arg.substr(0, eq);
  expected = arg.substr(eq + 1);
  return true;
}

// Check a single property assertion against an entity.
// Returns empty string on match, error message on mismatch.
inline std::string check_ui_property(const Entity &entity,
                                      const std::string &prop,
                                      const std::string &expected) {
  const auto &cmp = entity.get<ui::UIComponent>();
  RectangleType rect = get_screen_rect(entity);

  long actual_int = 0;
  float actual_float = 0.f;
  bool is_int_prop = true;

  if (prop == "x") { actual_float = rect.x; actual_int = std::lroundf(rect.x); }
  else if (prop == "y") { actual_float = rect.y; actual_int = std::lroundf(rect.y); }
  else if (prop == "w") { actual_float = rect.width; actual_int = std::lroundf(rect.width); }
  else if (prop == "h") { actual_float = rect.height; actual_int = std::lroundf(rect.height); }
  else if (prop == "hidden") {
    std::string actual_str = cmp.should_hide ? "true" : "false";
    if (actual_str != expected)
      return std::format("{}={} but got {}", prop, expected, actual_str);
    return "";
  }
  else if (prop == "text") {
    is_int_prop = false;
    if (!entity.has<ui::HasLabel>())
      return std::format("text={} but element has no label", expected);
    const auto &label = entity.get<ui::HasLabel>().label;
    if (label != expected)
      return std::format("text=\"{}\" but got \"{}\"", expected, label);
    return "";
  }
  else if (prop == "accessible_name" || prop == "role" ||
           prop == "accessible_value" || prop == "accessible_description") {
    is_int_prop = false;
    if (!entity.has<ui::HasAccessibility>())
      return std::format("{}={} but element has no accessibility semantics",
                         prop, expected);
    const auto &a = entity.get<ui::HasAccessibility>();
    std::string actual = prop == "role" ? ui::accessible_role_name(a.role)
                         : prop == "accessible_name" ? a.name
                         : prop == "accessible_value" ? a.value
                                                      : a.description;
    if (actual != expected)
      return std::format("{}=\"{}\" but got \"{}\"", prop, expected, actual);
    return "";
  }
  else if (prop == "scroll_x" || prop == "scroll_y") {
    if (!entity.has<ui::HasScrollView>())
      return std::format("{}={} but element has no scroll view", prop, expected);
    actual_float = prop == "scroll_x"
                       ? entity.get<ui::HasScrollView>().scroll_offset.x
                       : entity.get<ui::HasScrollView>().scroll_offset.y;
    actual_int = std::lroundf(actual_float);
  }
  else if (prop == "bg" || prop == "fg") {
    Color want;
    if (!parse_hex_color(expected, want))
      return std::format("{}={} is not a #rrggbb[aa] colour", prop, expected);
    Color actual;
    if (prop == "bg") {
      if (!entity.has<HasColor>())
        return std::format("bg={} but element has no colour", expected);
      actual = entity.get<HasColor>().color();
    } else {
      if (!entity.has<ui::HasLabel>())
        return std::format("fg={} but element has no label", expected);
      actual = ui::detail::resolve_label_color(
          entity.get<ui::HasLabel>(), ui::imm::ThemeDefaults::get().get_theme());
    }
    // Match what rendering draws: the colour above is the pre-opacity value,
    // and the fill / label paths scale alpha by the effective opacity (own
    // HasOpacity times ancestors'). Hover is not applied: it needs the live
    // pointer state and context theme, which this check cannot see.
    const float opacity = ui::detail::compute_effective_opacity(entity);
    if (opacity < 1.0f) actual = colors::opacity_pct(actual, opacity);
    if (actual.r != want.r || actual.g != want.g || actual.b != want.b ||
        actual.a != want.a)
      return std::format("{}={} but got {}", prop, format_hex_color(want),
                         format_hex_color(actual));
    return "";
  }
  else {
    return std::format("unknown property '{}'", prop);
  }

  if (is_int_prop) {
    if (expected.find_first_of(".eE") != std::string::npos) {
      const float expected_float = std::stof(expected);
      if (std::fabs(actual_float - expected_float) > 0.01f)
        return std::format("{}={} but got {}", prop, expected,
                           format_dim(actual_float));
      return "";
    }
    long expected_int = std::stol(expected);
    if (actual_int != expected_int)
      return std::format("{}={} but got {}", prop, expected_int, actual_int);
  }
  return "";
}

struct HandleAssertUICommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("assert_ui")) return;
    if (!cmd.has_args(2)) {
      cmd.fail("assert_ui requires: <name> <prop>=<value> [...]");
      return;
    }
    if (render_checkpoint_pending(cmd)) return;

    std::string name = cmd.args[0];
    std::string scope_name, scope_err;
    auto props = split_scope_props(cmd, 1, scope_name, scope_err);
    if (!scope_err.empty()) { cmd.fail(scope_err); return; }
    EntityID scope = -1;
    if (!scope_or_done(cmd, "assert_ui", scope_name, true, scope)) return;
    auto res = resolve_ui_single(name, scope, UIMatchKind::DebugName,
                                 UIVisibility::Rendered);
    if (!res.ambiguous.empty()) { cmd.fail(res.ambiguous); return; }
    if (!res.entity) {
      cmd.retry();  // Element may not be rendered yet
      return;
    }
    Entity &entity = res.entity.asE();
    for (const std::string &p : props) {
      std::string prop, expected;
      if (!parse_prop_assertion(p, prop, expected)) {
        cmd.fail(std::format("assert_ui: malformed assertion '{}'", p));
        return;
      }
      std::string err = check_ui_property(entity, prop, expected);
      if (!err.empty()) {
        cmd.retry_with(std::format("assert_ui '{}': {}", name, err));
        return;
      }
    }
    cmd.consume();
  }
};

struct HandleExpectPointInCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("expect_point_in")) return;
    std::string scope_name, scope_err;
    auto pos = strip_trailing_scope(cmd, 0, 3, scope_name, scope_err);
    if (!scope_err.empty()) { cmd.fail(scope_err); return; }
    if (pos.size() < 3) {
      cmd.fail("expect_point_in requires: <name> <x> <y>");
      return;
    }
    float x = 0.f;
    float y = 0.f;
    try {
      auto [sw, sh] = e2e_screen_size();
      x = cmd.coord_arg(1, sw);
      y = cmd.coord_arg(2, sh);
    } catch (...) {
      cmd.fail(std::format("expect_point_in: invalid coordinate '{}' '{}'",
                           pos[1], pos[2]));
      return;
    }
    if (render_checkpoint_pending(cmd)) return;
    EntityID scope = -1;
    if (!scope_or_done(cmd, "expect_point_in", scope_name, true, scope))
      return;
    auto res = resolve_ui_single(pos[0], scope, UIMatchKind::DebugName,
                                 UIVisibility::Rendered);
    if (!res.ambiguous.empty()) { cmd.fail(res.ambiguous); return; }
    if (!res.entity) {
      cmd.retry();
      return;
    }
    Entity &entity = res.entity.asE();
    RectangleType rect = get_screen_rect(entity);
    if (ui::is_mouse_inside(input::MousePosition{x, y}, rect)) {
      cmd.consume();
      return;
    }
    cmd.retry_with(std::format(
        "expect_point_in '{}': point ({:g},{:g}) is outside rect "
        "({:g},{:g} {:g}x{:g})",
        pos[0], x, y, rect.x, rect.y, rect.width, rect.height));
  }
};

struct HandleAssertUITextCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("assert_ui_text")) return;
    if (!cmd.has_args(2)) {
      cmd.fail("assert_ui_text requires: \"<text>\" <prop>=<value> [...]");
      return;
    }
    if (render_checkpoint_pending(cmd)) return;

    std::string text = cmd.args[0];
    std::string scope_name, scope_err;
    auto rest = split_scope_props(cmd, 1, scope_name, scope_err);
    if (!scope_err.empty()) { cmd.fail(scope_err); return; }
    bool absent = false;
    std::vector<std::string> props;
    for (const std::string &tok : rest) {
      if (tok == "absent") {
        absent = true;
        continue;
      }
      std::string prop, expected;
      if (!parse_prop_assertion(tok, prop, expected)) {
        cmd.fail(std::format("assert_ui_text: malformed '{}'", tok));
        return;
      }
      props.push_back(tok);
    }
    if (absent && !props.empty()) {
      cmd.fail("assert_ui_text: 'absent' cannot combine with property checks");
      return;
    }
    EntityID scope = -1;
    if (!scope_or_done(cmd, "assert_ui_text", scope_name, true, scope))
      return;
    auto candidates = resolve_ui_candidates(
        text, scope, UIMatchKind::TextExact, UIVisibility::RenderedPartiallyVisible);
    if (absent) {
      if (cmd.frames_alive == 0) {
        cmd.retry();  // Let a frame render; absence before that proves nothing.
        return;
      }
      if (candidates.empty()) {
        cmd.consume();
        return;
      }
      cmd.retry_with(std::format("assert_ui_text \"{}\": {} matching element(s) still present",
                                 text, candidates.size()));
      return;
    }
    if (candidates.empty()) {
      cmd.retry();
      return;
    }
    if (candidates.size() > 1) {
      std::string list;
      for (Entity &e : candidates) {
        if (!list.empty()) list += "; ";
        list += describe_candidate(e);
      }
      cmd.fail(std::format("{} elements match '{}'; scope it with under=<scope> "
                           "(in=<scope> accepted as alias) — candidates: {}",
                           candidates.size(), text, list));
      return;
    }
    Entity &entity = candidates[0].get();
    for (const std::string &tok : props) {
      std::string prop, expected;
      parse_prop_assertion(tok, prop, expected);
      std::string err = check_ui_property(entity, prop, expected);
      if (!err.empty()) {
        cmd.retry_with(std::format("assert_ui_text \"{}\": {}", text, err));
        return;
      }
    }
    cmd.consume();
  }
};

// expect_no_ui <debug_name>: fails if a rendered element has the name.
struct HandleExpectNoUICommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("expect_no_ui")) return;
    if (!cmd.has_args(1)) {
      cmd.fail("expect_no_ui requires: <debug_name>");
      return;
    }
    if (render_checkpoint_pending(cmd)) return;
    if (cmd.frames_alive == 0) {
      cmd.retry();
      return;
    }
    const std::string name = cmd.args[0];
    auto opt = ui_query()
        .whereHasComponent<ui::UIComponent>()
        .whereHasComponent<ui::UIComponentDebug>()
        .whereLambda([&](const Entity &e) {
          return e.get<ui::UIComponentDebug>().name_value == name &&
                 e.get<ui::UIComponent>().was_rendered_to_screen;
        })
        .gen_first();
    if (opt.has_value()) {
      cmd.retry_with(std::format("expect_no_ui: '{}' still present (expected it to be gone)", name));
      return;
    }
    cmd.consume();
  }
};

// Where the caret is, which end of a selection it is on, and pointer
// work by byte.
//
//   expect_input_caret <field> <byte> [anchor <byte>|anchor=none]
//   expect_caret_aligned <field> [with_selection]
//                        [with_placeholder <name>]
//   click_text_byte <field> <byte>
//   drag_text_bytes <field> <from> <to>
//   double_click_text_byte <field> <byte>
//   ... each with [under=<scope>]
//
// expect_input_selection compares a normalised range, so a selection
// extended leftwards and one extended rightwards read the same and
// the commonest editing bug -- a movement collapsing a selection to
// the wrong end -- cannot be caught, because both ends were in the
// answer either way. The caret is the moving end and the anchor the
// fixed one, and those differ after a shift-left.
//
// The probe and the pointer verbs do not re-derive the renderer's
// arithmetic. A label's box is not where its glyphs start, because
// the renderer adds the theme inset and the field's scroll inside
// the draw, and a second derivation here would agree with the widget
// exactly where the widget is wrong. Instead they turn on the draw
// capture for a frame and read the calls that actually painted: the
// text call for the line the byte is on, whose position is the glyph
// origin and whose height is the drawn font size, and the rectangle
// for the caret itself. The expected edge is that origin plus the
// advance of the text before the byte, measured in the face the line
// names at the size the draw used. So a click lands on the glyph
// edge before a byte whatever the face, inset, padding, or scroll
// did, and a misalignment arrives as a signed distance rather than a
// verdict about a picture.
//
// That is also why these do not wait for one glyph origin in the
// widgets themselves: they measure the drawn one, and they will
// happily report the distance while the widgets disagree with it.
//
// A masked field is refused by the capture commands. Its drawn text
// is one mask character per codepoint and the state does not carry
// which character, so a byte edge read off it would be a guess;
// expect_input_caret still works there. A drag is real pointer work,
// so it does what the widget does with a drag -- text_area extends
// its selection past the press threshold, and a field with no drag
// listener will not select because a hand could not make it either.
struct HandleCaretCommands : System<PendingE2ECommand> {
  // Half a pixel of origin snapping either way is layout, not
  // misalignment: the renderer rounds each widget's origin before it
  // draws, and the line and the caret round separately.
  static constexpr float kTolerance = 0.75f;
  static constexpr int kSamples = 30;

  // One capture at a time, like one trace: the runner dispatches one
  // command at a time, and the running command's release restores
  // the blink and the capture however it ends.
  int samples_ = 0;
  int phase_ = 0;
  float x1_ = 0.f, y1_ = 0.f, x2_ = 0.f, y2_ = 0.f;
  bool capture_was_enabled_ = false;
  EntityID blink_field_ = -1;
  float blink_rate_ = 0.f, blink_timer_ = 0.f;

  static text_input::HasTextInputState *state_of(Entity &entity) {
    if (entity.has<text_input::HasTextAreaState>())
      return &entity.get<text_input::HasTextAreaState>();
    if (entity.has<text_input::HasTextInputState>())
      return &entity.get<text_input::HasTextInputState>();
    return nullptr;
  }
  static std::string name_of(const Entity &entity) {
    return entity.has<ui::UIComponentDebug>()
               ? entity.get<ui::UIComponentDebug>().name()
               : std::string();
  }
  static void collect(Entity &entity, std::vector<Entity *> &out) {
    out.push_back(&entity);
    if (!entity.has<ui::UIComponent>()) return;
    for (const EntityID child : entity.get<ui::UIComponent>().children) {
      auto opt = ui::UICollectionHolder::getEntityForID(child);
      if (opt.valid()) collect(opt.asE(), out);
    }
  }

  struct Field {
    Entity *entity = nullptr;
    std::string error;
    bool fatal = false;
  };
  static Field find_field(const std::string &name, EntityID scope) {
    auto candidates = resolve_ui_candidates(
        name, scope, UIMatchKind::DebugName, UIVisibility::BuiltLastFrame,
        [](Entity &e) { return state_of(e) != nullptr; });
    if (candidates.empty())
      return {nullptr, std::format("no built text field named '{}'", name),
              false};
    if (candidates.size() > 1)
      return {nullptr,
              std::format("{} built text fields match '{}'; scope it with "
                          "under=<scope> — candidates: {}",
                          candidates.size(), name,
                          describe_candidates(candidates)),
              true};
    return {&candidates[0].get(), "", false};
  }

  static const capture::DrawnCall *drawn(const Entity &entity,
                                         const char *op_a,
                                         const char *op_b = nullptr) {
    const capture::DrawnCall *out = nullptr;
    for (const auto &call : capture::calls()) {
      if (call.entity_id != static_cast<int>(entity.id)) continue;
      if (call.op == op_a || (op_b && call.op == op_b)) out = &call;
    }
    return out;
  }

  // The face the renderer drew a label in: its own font name with its
  // weight resolved, the same two fields render() hands set_active.
  static std::string face_of(const Entity &entity, ui::FontManager &fonts) {
    const auto &cmp = entity.get<ui::UIComponent>();
    return fonts.resolve_weighted(cmp.resolved_font_name(), cmp.font_weight);
  }
  static float advance(const Entity &line, ui::FontManager &fonts,
                       const std::string &face, const std::string &text,
                       float size) {
    if (text.empty()) return 0.f;
    const float spacing =
        1.f + line.get<ui::HasLabel>().letter_spacing;
    return measure_text(fonts.get_font(face), text.c_str(), size, spacing).x;
  }

  struct Line {
    Entity *entity = nullptr;
    const capture::DrawnCall *call = nullptr;
    std::string text;
    size_t column = 0;
    size_t row = 0;
    std::string error;
  };
  // The drawn line a byte is on, and the text before it there. Byte
  // offsets throughout: the caret is one and the visual lines are
  // byte ranges, so an accent before it measures as the bytes it
  // occupies.
  static Line line_for_byte(Entity &root, size_t byte) {
    Line out;
    auto *state = state_of(root);
    const std::string text = state->text();
    if (byte > text.size()) {
      out.error = std::format("byte {} is past the {} bytes in the field",
                              byte, text.size());
      return out;
    }
    if (byte < text.size() &&
        (static_cast<unsigned char>(text[byte]) & 0xc0) == 0x80) {
      out.error =
          std::format("byte {} is inside a character, not at its edge", byte);
      return out;
    }
    std::vector<Entity *> tree;
    collect(root, tree);
    std::vector<Entity *> lines;
    for (Entity *entity : tree) {
      const std::string name = name_of(*entity);
      if (name == "text_area_line" || name == "text_area_placeholder" ||
          name == "text_input_field")
        lines.push_back(entity);
    }
    if (lines.empty()) {
      out.error = "no line in the field's tree";
      return out;
    }
    out.text = text;
    out.column = byte;
    out.entity = lines.front();
    if (root.has<text_input::HasTextAreaState>()) {
      auto &area = root.get<text_input::HasTextAreaState>();
      if (area.layout_cache.line_count() == 0) {
        out.error = "the field has not laid its text out yet";
        return out;
      }
      out.row = area.layout_cache.line_at_offset(byte);
      out.column = area.layout_cache.column_at_offset(byte);
      out.text = area.layout_cache.line_text(text, out.row);
      const size_t first =
          area.area_config.line_height > 0.f
              ? static_cast<size_t>(area.scroll_offset_y /
                                    area.area_config.line_height)
              : 0;
      std::sort(lines.begin(), lines.end(), [](Entity *a, Entity *b) {
        return get_screen_rect(*a).y < get_screen_rect(*b).y;
      });
      if (out.row < first || out.row - first >= lines.size()) {
        out.error = std::format("row {} is outside the {} drawn lines from {}",
                                out.row, lines.size(), first);
        return out;
      }
      out.entity = lines[out.row - first];
    }
    out.call = drawn(*out.entity, "text");
    if (!out.call) out.error = "the frame painted no glyphs for the field";
    return out;
  }

  // under= off the arguments, wherever it sits. False when failed.
  static bool take_scope(PendingE2ECommand &cmd,
                         std::vector<std::string> &args,
                         std::string &scope_name) {
    std::vector<std::string> kept;
    for (const std::string &arg : args) {
      if (arg.starts_with("under=") || arg.starts_with("in=")) {
        const std::string value = arg.substr(arg.find('=') + 1);
        if (!scope_name.empty() && scope_name != value) {
          cmd.fail(std::format("{}: duplicate scope '{}' and '{}'", cmd.name,
                               scope_name, value));
          return false;
        }
        scope_name = value;
      } else {
        kept.push_back(arg);
      }
    }
    args = std::move(kept);
    return true;
  }
  static bool byte_arg(PendingE2ECommand &cmd, const std::string &text,
                       size_t &out) {
    if (text.empty() ||
        text.find_first_not_of("0123456789") != std::string::npos) {
      cmd.fail(
          std::format("{}: '{}' is not a byte offset", cmd.name, text));
      return false;
    }
    try {
      out = std::stoull(text);
    } catch (const std::exception &) {
      cmd.fail(std::format("{}: '{}' is not a byte offset", cmd.name, text));
      return false;
    }
    return true;
  }

  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed()) return;
    if (cmd.is("expect_input_caret")) return expect_caret(cmd);
    if (cmd.is("expect_caret_aligned")) return aligned(cmd);
    if (cmd.is("click_text_byte") || cmd.is("drag_text_bytes") ||
        cmd.is("double_click_text_byte"))
      return pointer(cmd);
  }

private:
  // The field a command names, or nothing with the command already
  // retried or failed. A missing field retries like every other
  // assertion; two of them is a script that has to say which.
  Entity *field_or_done(PendingE2ECommand &cmd, const std::string &name,
                        const std::string &scope_name) {
    EntityID scope = -1;
    if (!scope_or_done(cmd, cmd.name, scope_name, true, scope)) return nullptr;
    const Field found = find_field(name, scope);
    if (found.entity) return found.entity;
    if (found.fatal)
      cmd.fail(std::format("{}: {}", cmd.name, found.error));
    else
      cmd.retry_with(std::format("{}: {}", cmd.name, found.error));
    return nullptr;
  }

  void expect_caret(PendingE2ECommand &cmd) {
    std::vector<std::string> args = cmd.args;
    std::string scope_name;
    if (!take_scope(cmd, args, scope_name)) return;
    if (args.size() < 2) {
      cmd.fail("expect_input_caret requires <field> <byte> "
               "[anchor <byte>|anchor=none] [under=<scope>]");
      return;
    }
    size_t want = 0;
    if (!byte_arg(cmd, args[1], want)) return;
    std::optional<std::optional<size_t>> want_anchor;
    for (size_t i = 2; i < args.size(); ++i) {
      std::string value;
      if (args[i] == "anchor" && i + 1 < args.size())
        value = args[++i];
      else if (args[i].starts_with("anchor="))
        value = args[i].substr(7);
      else {
        cmd.fail(std::format("expect_input_caret: unknown arg '{}'", args[i]));
        return;
      }
      if (want_anchor) {
        cmd.fail("expect_input_caret: one anchor, not two");
        return;
      }
      if (value == "none") {
        want_anchor = std::optional<size_t>();
      } else {
        size_t anchor = 0;
        if (!byte_arg(cmd, value, anchor)) return;
        want_anchor = anchor;
      }
    }
    Entity *root = field_or_done(cmd, args[0], scope_name);
    if (!root) return;
    const auto *state = state_of(*root);
    if (state->cursor_position == want &&
        (!want_anchor || state->selection_anchor == *want_anchor)) {
      cmd.consume();
      return;
    }
    cmd.retry_with(std::format(
        "expect_input_caret '{}': caret={} anchor={} text='{}', expected "
        "caret={}{}",
        args[0], state->cursor_position,
        state->selection_anchor ? std::to_string(*state->selection_anchor)
                                : std::string("none"),
        state->text(), want,
        want_anchor ? std::format(" anchor={}",
                                  *want_anchor ? std::to_string(**want_anchor)
                                               : std::string("none"))
                    : std::string()));
  }

  // Arms one captured frame. True on the frame it armed, which is a
  // frame with nothing to read yet.
  bool arm(PendingE2ECommand &cmd, Entity *root, bool hold_blink) {
    if (!cmd.start_running(0.f, [this] { release(); })) return false;
    samples_ = phase_ = 0;
    capture_was_enabled_ = capture::enabled();
    capture::enable();
    capture::clear();
    if (hold_blink && root) {
      // A hidden caret paints nothing, and which half of the cycle a
      // script lands in is wall clock, not alignment.
      auto *state = state_of(*root);
      blink_field_ = root->id;
      blink_rate_ = state->cursor_blink_rate;
      blink_timer_ = state->cursor_blink_timer;
      state->cursor_blink_timer = 0.f;
      state->cursor_blink_rate = 10.f;
    }
    return true;
  }
  void release() {
    if (blink_field_ >= 0) {
      if (auto opt = ui::UICollectionHolder::getEntityForID(blink_field_);
          opt.valid()) {
        if (auto *state = state_of(opt.asE())) {
          state->cursor_blink_rate = blink_rate_;
          state->cursor_blink_timer = blink_timer_;
        }
      }
    }
    blink_field_ = -1;
    if (capture_was_enabled_)
      capture::enable();
    else
      capture::disable();
    samples_ = phase_ = 0;
  }
  // Another frame of paint, or the budget is spent and the last
  // reading is the failure. Field geometry converges over a frame or
  // two -- the widget reads last frame's padding -- so a fresh
  // capture gets the grace every other assertion gets.
  void again(PendingE2ECommand &cmd, const std::string &report) {
    if (++samples_ >= kSamples) {
      cmd.fail(report);
      return;
    }
    cmd.report_progress(report);
    capture::clear();
  }

  void aligned(PendingE2ECommand &cmd) {
    std::vector<std::string> args = cmd.args;
    std::string scope_name;
    if (!take_scope(cmd, args, scope_name)) return;
    if (args.empty()) {
      cmd.fail("expect_caret_aligned requires <field> [with_selection] "
               "[with_placeholder <name>] [under=<scope>]");
      return;
    }
    bool want_selection = false;
    std::string placeholder;
    for (size_t i = 1; i < args.size(); ++i) {
      if (args[i] == "with_selection")
        want_selection = true;
      else if (args[i] == "with_placeholder" && i + 1 < args.size())
        placeholder = args[++i];
      else {
        cmd.fail(std::format("expect_caret_aligned: unknown arg '{}'", args[i]));
        return;
      }
    }
    Entity *root = field_or_done(cmd, args[0], scope_name);
    if (!root) return;
    auto *state = state_of(*root);
    if (state->masked) {
      cmd.fail(std::format(
          "expect_caret_aligned '{}': a masked field draws one character "
          "per codepoint, so its glyph edges are not its byte edges",
          args[0]));
      return;
    }
    auto *fonts = EntityHelper::get_singleton_cmp<ui::FontManager>();
    if (!fonts) {
      cmd.fail("expect_caret_aligned: no FontManager singleton to measure "
               "the drawn face with");
      return;
    }
    if (arm(cmd, root, true)) return;

    const auto report_for = [&](const std::string &why) {
      return std::format("expect_caret_aligned '{}': {}", args[0], why);
    };
    std::vector<Entity *> tree;
    collect(*root, tree);
    Entity *caret = nullptr;
    std::vector<Entity *> bands;
    for (Entity *entity : tree) {
      const std::string name = name_of(*entity);
      if (name == "cursor" || name == "text_area_cursor") caret = entity;
      if (name == "selection" || name == "text_area_selection")
        bands.push_back(entity);
    }
    if (!caret) {
      again(cmd, report_for("no caret in the field's tree (is it focused?)"));
      return;
    }
    const Line line = line_for_byte(*root, state->cursor_position);
    if (!line.call) {
      again(cmd, report_for(line.error));
      return;
    }
    const auto *caret_call = drawn(*caret, "rectangle_rounded", "rectangle");
    if (!caret_call) {
      again(cmd, report_for("the frame painted no caret"));
      return;
    }
    const bool area = root->has<text_input::HasTextAreaState>();
    const std::string face = face_of(*line.entity, *fonts);
    const float size = line.call->rect.height;
    const float prefix =
        advance(*line.entity, *fonts, face, line.text.substr(0, line.column),
                size);
    const float want_x = line.call->rect.x + prefix;
    const float dx = caret_call->rect.x - want_x;
    // Vertically the two widgets promise different things, so each is
    // held to its own. A text area centres an 80%-of-line caret in
    // the line and the renderer centres the glyph block in that same
    // line, so their centres belong together. A text input sizes its
    // caret to the font and starts it where the glyphs start, so
    // their tops belong together.
    const float glyph_h =
        measure_text(fonts->get_font(face), "Ag", size, 1.f).y;
    const float dy =
        area ? (caret_call->rect.y + caret_call->rect.height * 0.5f) -
                   (line.call->rect.y + glyph_h * 0.5f)
             : caret_call->rect.y - line.call->rect.y;
    bool ok = std::fabs(dx) <= kTolerance && std::fabs(dy) <= kTolerance;
    std::string report = std::format(
        "dx={:+.2f} dy={:+.2f} (tol {:.2f}) face={} size={:.2f} row={} "
        "byte={}/{} glyphs at {:.2f},{:.2f} prefix={:.2f} caret at "
        "{:.2f},{:.2f} {:.1f}x{:.1f} text='{}'",
        dx, dy, kTolerance, face, size, line.row, state->cursor_position,
        state->text().size(), line.call->rect.x, line.call->rect.y, prefix,
        caret_call->rect.x, caret_call->rect.y, caret_call->rect.width,
        caret_call->rect.height, line.text);

    if (want_selection) {
      // The band comes from the same widget arithmetic as the caret,
      // so a fix that moved only the caret would pass every caret
      // script while the highlight still sat half a character off
      // the words.
      if (bands.size() != 1 || !state->has_selection()) {
        again(cmd, report_for(report + std::format(
                                           " | wanted one selection band, "
                                           "found {} (selection {})",
                                           bands.size(),
                                           state->has_selection() ? "yes"
                                                                  : "no")));
        return;
      }
      const auto *band = drawn(*bands.front(), "rectangle_rounded", "rectangle");
      if (!band) {
        again(cmd, report_for(report + " | the frame painted no selection band"));
        return;
      }
      size_t from = state->selection_start();
      size_t to = state->selection_end();
      if (area) {
        const size_t start =
            root->get<text_input::HasTextAreaState>()
                .layout_cache.line(line.row)
                .source_offset;
        from = from > start ? from - start : 0;
        to = to > start ? std::min(to - start, line.text.size()) : 0;
      }
      const float want_l =
          line.call->rect.x +
          advance(*line.entity, *fonts, face, line.text.substr(0, from), size);
      const float want_r =
          line.call->rect.x +
          advance(*line.entity, *fonts, face, line.text.substr(0, to), size);
      const float band_dx = band->rect.x - want_l;
      const float band_dr = band->rect.x + band->rect.width - want_r;
      const float band_dy =
          area ? (band->rect.y + band->rect.height * 0.5f) -
                     (line.call->rect.y + glyph_h * 0.5f)
               : band->rect.y - line.call->rect.y;
      ok = ok && std::fabs(band_dx) <= kTolerance &&
           std::fabs(band_dr) <= kTolerance && std::fabs(band_dy) <= kTolerance;
      report += std::format(
          " | selection dx={:+.2f} dy={:+.2f} right={:+.2f} band at "
          "{:.2f},{:.2f} {:.2f}x{:.2f}",
          band_dx, band_dy, band_dr, band->rect.x, band->rect.y,
          band->rect.width, band->rect.height);
    }
    if (!placeholder.empty()) {
      // A hint placed by a constant can agree with the caret at one
      // window size and sit inside its own first letter at another.
      auto hints = resolve_ui_candidates(placeholder, -1,
                                         UIMatchKind::DebugName,
                                         UIVisibility::BuiltLastFrame);
      const capture::DrawnCall *hint = nullptr;
      if (hints.size() == 1)
        for (const auto &call : capture::calls())
          if (call.entity_id == static_cast<int>(hints[0].get().id) &&
              call.op == "text" && call.text.size() > 1)
            hint = &call;
      if (!state->text().empty() || !hint) {
        again(cmd, report_for(report +
                              std::format(" | placeholder '{}': {} built, "
                                          "painted {}, draft '{}'",
                                          placeholder, hints.size(),
                                          hint ? "yes" : "no", state->text())));
        return;
      }
      const float hint_dx = hint->rect.x - want_x;
      const float hint_dsize = hint->rect.height - size;
      ok = ok && std::fabs(hint_dx) <= kTolerance &&
           std::fabs(hint_dsize) <= 0.25f;
      report += std::format(
          " | placeholder dx={:+.2f} dsize={:+.2f} hint at {:.2f},{:.2f} "
          "size={:.2f} '{}'",
          hint_dx, hint_dsize, hint->rect.x, hint->rect.y, hint->rect.height,
          hint->text);
    }
    if (ok) {
      log_info("[E2E] caret {}: {}", args[0], report);
      cmd.consume();
      return;
    }
    again(cmd, report_for(report));
  }

  void pointer(PendingE2ECommand &cmd) {
    std::vector<std::string> args = cmd.args;
    std::string scope_name;
    if (!take_scope(cmd, args, scope_name)) return;
    const bool drag = cmd.is("drag_text_bytes");
    if (args.size() != (drag ? 3u : 2u)) {
      cmd.fail(std::format("{} requires <field> <byte>{} [under=<scope>]",
                           cmd.name, drag ? " <byte>" : ""));
      return;
    }
    size_t from = 0, to = 0;
    if (!byte_arg(cmd, args[1], from)) return;
    if (drag && !byte_arg(cmd, args[2], to)) return;

    // Later phases: the points came off the captured frame, and the
    // pointer now moves across real frames so the widget sees press,
    // held move, and release the way it would from a hand.
    if (phase_ > 0) {
      ++phase_;
      if (drag && phase_ == 2) {
        test_input::set_mouse_position(x2_, y2_);
      } else if (drag && phase_ >= 3) {
        test_input::simulate_mouse_release();
        cmd.consume();
      } else if (!drag && phase_ >= 4) {
        test_input::simulate_click(x1_, y1_);
        cmd.consume();
      }
      return;
    }

    Entity *root = field_or_done(cmd, args[0], scope_name);
    if (!root) return;
    if (state_of(*root)->masked) {
      cmd.fail(std::format(
          "{} '{}': a masked field draws one character per codepoint, so "
          "its glyph edges are not its byte edges",
          cmd.name, args[0]));
      return;
    }
    auto *fonts = EntityHelper::get_singleton_cmp<ui::FontManager>();
    if (!fonts) {
      cmd.fail(std::format(
          "{}: no FontManager singleton to measure the drawn face with",
          cmd.name));
      return;
    }
    if (arm(cmd, root, false)) return;

    const auto point_for =
        [&](size_t byte) -> std::optional<std::pair<float, float>> {
      const Line line = line_for_byte(*root, byte);
      if (!line.call) return std::nullopt;
      return std::pair{
          line.call->rect.x +
              advance(*line.entity, *fonts, face_of(*line.entity, *fonts),
                      line.text.substr(0, line.column), line.call->rect.height),
          line.call->rect.y + line.call->rect.height * 0.5f};
    };
    const auto first = point_for(from);
    const auto second = drag ? point_for(to) : first;
    if (!first || !second) {
      const Line line = line_for_byte(*root, first ? to : from);
      again(cmd, std::format("{} '{}': {}", cmd.name, args[0], line.error));
      return;
    }
    x1_ = first->first;
    y1_ = first->second;
    x2_ = second->first;
    y2_ = second->second;
    log_info("[E2E] {} {} at {:.2f},{:.2f} -> {:.2f},{:.2f}", cmd.name,
             args[0], x1_, y1_, x2_, y2_);
    if (cmd.is("click_text_byte")) {
      test_input::simulate_click(x1_, y1_);
      cmd.consume();
      return;
    }
    phase_ = 1;
    if (drag)
      press_mouse_at(x1_, y1_);
    else
      test_input::simulate_click(x1_, y1_);
  }
};

// What holds focus and what set it. dump_ui says WHICH widget is focused; it
// could not say WHY, so a screen whose Tab order broke had nothing to read.
template <typename InputAction>
struct HandleDumpFocusCommand : System<PendingE2ECommand> {
  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("dump_focus")) return;
    auto *ctx = EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>();
    if (!ctx) {
      cmd.fail("dump_focus: UIContext not found");
      return;
    }
    std::string holder = "nothing";
    if (ctx->focus_id != ctx->ROOT) {
      auto opt = ui::UICollectionHolder::getEntityForID(ctx->focus_id);
      holder = (opt.valid() && opt.asE().template has<ui::UIComponentDebug>())
                   ? opt.asE().template get<ui::UIComponentDebug>().name()
                   : std::format("entity {}", ctx->focus_id);
    }
    log_info("[E2E] dump_focus: '{}' holds focus, set by {}", holder,
             ctx->focus_origin());
    cmd.consume();
  }
};

struct HandleDumpUICommand : System<PendingE2ECommand> {
  using DumpFn = std::function<void(const std::string &, const std::string &)>;

  explicit HandleDumpUICommand(DumpFn fn = nullptr)
      : dump_fn_(std::move(fn)) {}

  virtual void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("dump_ui")) return;
    if (!cmd.has_args(1)) { cmd.fail("dump_ui requires a name argument"); return; }
    if (render_checkpoint_pending(cmd)) return;

    std::string dump_name = cmd.args[0];
    std::string subtree_root = cmd.has_args(2) ? cmd.args[1] : "";

    std::string xml;
    xml.reserve(8192);

    if (!subtree_root.empty()) {
      auto opt = ui_query()
          .whereHasComponent<ui::UIComponent>()
          .whereHasComponent<ui::UIComponentDebug>()
          .whereLambda([&](const Entity &e) {
            return e.get<ui::UIComponentDebug>().name_value.find(subtree_root)
                   != std::string::npos &&
                   e.get<ui::UIComponent>().was_rendered_to_screen;
          })
          .gen_first();
      if (opt.has_value()) {
        dump_ui_node(xml, opt.asE(), 0);
      }
    } else {
      for (Entity &e : ui_query()
          .whereHasComponent<ui::UIComponent>()
          .whereLambda([&](const Entity &e) {
            return e.get<ui::UIComponent>().parent == -1;
          })
          .gen()) {
        auto &cmp = e.get<ui::UIComponent>();
        if (cmp.was_rendered_to_screen) {
          dump_ui_node(xml, e, 0);
        } else {
          // Root is a container (e.g., UIContext entity); dump its rendered
          // children directly
          for (EntityID child_id : cmp.children) {
            OptEntity opt = ui::UICollectionHolder::getEntityForID(child_id);
            if (!opt.valid()) continue;
            Entity &child = opt.asE();
            if (!child.has<ui::UIComponent>()) continue;
            if (!child.get<ui::UIComponent>().was_rendered_to_screen) continue;
            dump_ui_node(xml, child, 0);
          }
        }
      }
    }

    // No sink means log it: a dump that goes nowhere reads as a broken command.
    if (dump_fn_) dump_fn_(dump_name, xml);
    else log_info("[E2E] dump_ui '{}':\n{}", dump_name, xml);
    cmd.consume();
  }

private:
  DumpFn dump_fn_;
};

// Register all UI command handlers.
// dump_fn receives (name, xml) for `dump_ui`; without one the dump is logged.
template <typename InputAction>
void register_ui_commands(SystemManager &sm,
                          HandleDumpUICommand::DumpFn dump_fn = nullptr) {
  // Semantic actions (preferred - works with your InputAction enum)
  sm.register_update_system(
      std::make_unique<HandleActionCommand<InputAction>>());
  sm.register_update_system(
      std::make_unique<HandleHoldActionCommand<InputAction>>());
  sm.register_update_system(
      std::make_unique<HandleReleaseActionCommand<InputAction>>());

  // Component interactions (auto-find by name/text)
  sm.register_update_system(
      std::make_unique<HandleClickUICommand<InputAction>>());
  sm.register_update_system(
      std::make_unique<HandleRightClickUICommand<InputAction>>());
  sm.register_update_system(
      std::make_unique<HandleRightClickTextCommand<InputAction>>());
  sm.register_update_system(
      std::make_unique<HandleClickTextCommand<InputAction>>());
  sm.register_update_system(
      std::make_unique<HandleClickButtonCommand<InputAction>>());
  sm.register_update_system(
      std::make_unique<HandleFocusUICommand<InputAction>>());
  sm.register_update_system(
      std::make_unique<HandleToggleCheckboxCommand<InputAction>>());
  sm.register_update_system(
      std::make_unique<HandleSetSliderCommand<InputAction>>());
  sm.register_update_system(
      std::make_unique<HandleSelectDropdownCommand<InputAction>>());

  // Raw key fallbacks (for edge cases)
  sm.register_update_system(std::make_unique<HandleTabCommand>());
  sm.register_update_system(std::make_unique<HandleShiftTabCommand>());
  sm.register_update_system(std::make_unique<HandleShiftTabRelease>());
  sm.register_update_system(std::make_unique<HandleEnterCommand>());
  sm.register_update_system(std::make_unique<HandleEscapeCommand>());
  sm.register_update_system(std::make_unique<HandleArrowCommand>());

  // Assertions
  sm.register_update_system(
      std::make_unique<HandleExpectFocusedCommand<InputAction>>());
  sm.register_update_system(
      std::make_unique<HandleExpectCheckboxCommand<InputAction>>());
  sm.register_update_system(
      std::make_unique<HandleExpectSliderCommand<InputAction>>());
  sm.register_update_system(
      std::make_unique<HandleExpectAccessibleCommand<InputAction>>());
  sm.register_update_system(
      std::make_unique<HandleExpectInputTextCommand<InputAction>>());
  sm.register_update_system(
      std::make_unique<HandleExpectInputSelectionCommand<InputAction>>());
  sm.register_update_system(
      std::make_unique<HandleExpectSelectedTextCommand<InputAction>>());
  sm.register_update_system(
      std::make_unique<HandleExpectClipboardCommand>());
  sm.register_update_system(
      std::make_unique<HandleExpectNoFocusCommand<InputAction>>());
  sm.register_update_system(
      std::make_unique<HandleExpectHoveredCommand<InputAction>>());
  sm.register_update_system(
      std::make_unique<HandleClickLabelCommand<InputAction>>());
  sm.register_update_system(
      std::make_unique<HandleMultiClickUICommand<InputAction, 2>>());
  sm.register_update_system(
      std::make_unique<HandleMultiClickUICommand<InputAction, 3>>());
  sm.register_update_system(std::make_unique<HandlePointerUICommand>());

  // UI property assertions
  sm.register_update_system(std::make_unique<HandleAssertUICommand>());
  sm.register_update_system(std::make_unique<HandleAssertUITextCommand>());
  sm.register_update_system(std::make_unique<HandleExpectPointInCommand>());
  sm.register_update_system(std::make_unique<HandleExpectNoUICommand>());
  sm.register_update_system(std::make_unique<HandleCaretCommands>());

  // Diagnostics
  sm.register_update_system(
      std::make_unique<HandleDumpFocusCommand<InputAction>>());
  sm.register_update_system(
      std::make_unique<HandleDumpUICommand>(std::move(dump_fn)));

  // Assertions over what was drawn. Registered here, in the function every
  // consumer already calls, because dump_ui shipped for months in a file
  // nobody registered and read as a typo when a script asked for it.
  capture::enable();
  sm.register_update_system(
      std::make_unique<draw_commands::HandleExpectDrawnCommand>());
  sm.register_update_system(
      std::make_unique<draw_commands::HandleExpectNotDrawnCommand>());
  sm.register_update_system(
      std::make_unique<draw_commands::HandleExpectDrawnAtCommand>());
  sm.register_update_system(
      std::make_unique<draw_commands::HandleDumpDrawsCommand>());
  sm.register_update_system(
      std::make_unique<draw_commands::HandleExpectDrawCallsBelowCommand>());
}

// All command packs in one call, in registration order.
template <typename InputAction>
void register_full_pack(SystemManager &sm,
                        HandleDumpUICommand::DumpFn dump_fn = nullptr) {
  register_builtin_handlers(sm);
  register_ui_commands<InputAction>(sm, std::move(dump_fn));
  perf_commands::register_perf_commands(sm);
  register_unknown_handler(sm);
  register_cleanup(sm);
}

} // namespace ui_commands
} // namespace testing
} // namespace afterhours
