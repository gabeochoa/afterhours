#pragma once

#include <any>
#include <functional>
#include <memory>
#include <vector>

#include "../../core/system.h"
#include "../../ecs.h"

namespace afterhours {
namespace ui {
namespace imm {

struct ComponentConfig;

using InitHook = std::function<void(void *, Entity &, const ComponentConfig &)>;
using UIExtensionSystemFactory = std::function<std::unique_ptr<SystemBase>()>;

inline std::vector<InitHook> &init_hooks() {
  static std::vector<InitHook> hooks;
  return hooks;
}

inline void register_init_hook(InitHook hook) {
  init_hooks().push_back(std::move(hook));
}

// What a hook usually wants from the context, without knowing its
// InputAction type. This is what lets a plugin header register its own
// bridge instead of every consumer calling a templated register function
// and frozen tracks being the price of forgetting.
struct InitHookInputs {
  bool hot = false;
  bool active = false;
  bool focus = false;
  // The widget the ring is drawn on, which is not always the focused one:
  // clusters and trays move it, and :focus-visible hides it.
  bool visual_focus = false;
};
inline InitHookInputs &current_init_inputs() {
  static thread_local InitHookInputs inputs;
  return inputs;
}

template <typename Ctx>
inline void run_init_hooks(Ctx &ctx, Entity &entity, const ComponentConfig &config) {
  current_init_inputs() = {ctx.was_hot(entity.id), ctx.was_active(entity.id),
                           ctx.has_focus(entity.id),
                           ctx.visual_focus_id == entity.id};
  for (const InitHook &hook : init_hooks())
    hook(static_cast<void *>(&ctx), entity, config);
}

// After label, border and the rest of init: a hook that paints text or a
// border is overwritten if it runs with the early hooks.
inline std::vector<InitHook> &post_init_hooks() {
  static std::vector<InitHook> hooks;
  return hooks;
}
inline void register_post_init_hook(InitHook hook) {
  post_init_hooks().push_back(std::move(hook));
}
template <typename Ctx>
inline void run_post_init_hooks(Ctx &ctx, Entity &entity,
                                const ComponentConfig &config) {
  current_init_inputs() = {ctx.was_hot(entity.id), ctx.was_active(entity.id),
                           ctx.has_focus(entity.id),
                           ctx.visual_focus_id == entity.id};
  for (const InitHook &hook : post_init_hooks())
    hook(static_cast<void *>(&ctx), entity, config);
}

inline std::vector<UIExtensionSystemFactory> &ui_extension_system_factories() {
  static std::vector<UIExtensionSystemFactory> factories;
  return factories;
}

inline void register_ui_extension_system(UIExtensionSystemFactory factory) {
  ui_extension_system_factories().push_back(std::move(factory));
}

// Whoever gets there first installs the one system that advances entity
// tracks in the UI tree. Several headers want it, and two copies would
// advance every animation twice a frame.
inline bool &track_advance_registered() {
  static bool v = false;
  return v;
}

// Systems that need final rects. These run at the front of the post-layout
// pass, before anything decides what's rendered or what the pointer is
// over, so a system here can still move a widget and have the rest of the
// frame agree about where it went. Layout animation is the reason this
// exists: it can't know a rect changed until autolayout has run.
inline std::vector<UIExtensionSystemFactory> &
ui_post_layout_system_factories() {
  static std::vector<UIExtensionSystemFactory> factories;
  return factories;
}

inline void register_ui_post_layout_system(UIExtensionSystemFactory factory) {
  ui_post_layout_system_factories().push_back(std::move(factory));
}

template <typename T>
inline std::vector<const T *> extensions_all(const ComponentConfig &config);

template <typename T>
inline const T *extensions_of(const ComponentConfig &config) {
  const std::vector<const T *> all = extensions_all<T>(config);
  return all.empty() ? nullptr : all.front();
}

} // namespace imm
} // namespace ui
} // namespace afterhours
