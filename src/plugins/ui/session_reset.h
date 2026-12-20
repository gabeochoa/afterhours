#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <unordered_set>

#include "../../measure_memo.h"
#include "../modal.h"
#include "../toast.h"
#include "text_effects.h"
#include "text_stroke.h"
#include "utilities.h"
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
#include "../e2e_testing/test_input.h"
#include "../e2e_testing/visible_text.h"
#endif

namespace afterhours {
namespace ui {

// The styling process globals, as one value. Capture it once the app has
// configured its theme: that snapshot is the app's pristine state, which no
// library default can stand in for.
struct UIStylingSnapshot {
  Theme theme;
  Theme app_default;
  std::map<imm::ComponentType, imm::ComponentConfig> component_configs;
  std::string default_font_name;
  Size default_font_size = pixels(16.f);
  bool enable_grid_snapping = false;
  PseudoLocale pseudo_locale = PseudoLocale::None;
  bool sort_draws_by_layer = false;
  ScalingMode scaling_mode = ScalingMode::Proportional;
  ValidationConfig validation;
};

inline UIStylingSnapshot capture_ui_styling() {
  const auto &themes = imm::ThemeDefaults::get();
  const auto &defaults = imm::UIStylingDefaults::get();
  return {themes.theme,
          themes.app_default,
          defaults.component_configs,
          defaults.default_font_name,
          defaults.default_font_size,
          defaults.enable_grid_snapping,
          defaults.pseudo_locale,
          defaults.sort_draws_by_layer,
          defaults.scaling_mode,
          defaults.validation};
}

inline void restore_ui_styling(const UIStylingSnapshot &snapshot) {
  auto &themes = imm::ThemeDefaults::get();
  themes.theme = snapshot.theme;
  themes.app_default = snapshot.app_default;
  auto &defaults = imm::UIStylingDefaults::get();
  defaults.component_configs = snapshot.component_configs;
  defaults.default_font_name = snapshot.default_font_name;
  defaults.default_font_size = snapshot.default_font_size;
  defaults.enable_grid_snapping = snapshot.enable_grid_snapping;
  defaults.pseudo_locale = snapshot.pseudo_locale;
  defaults.sort_draws_by_layer = snapshot.sort_draws_by_layer;
  defaults.scaling_mode = snapshot.scaling_mode;
  defaults.validation = snapshot.validation;
}

struct UISessionReset {
  // Without one, only the per-frame theme reverts to the app default;
  // styling a screen overwrote in UIStylingDefaults or app_default stays.
  std::optional<UIStylingSnapshot> styling;
  // App-owned state the library cannot know about: its own singletons,
  // font faces it wants dropped or reloaded, inline objects, settings.
  // Loaded fonts otherwise survive, which is what a host switching screens
  // or resolutions inside one graphics session wants.
  std::function<void()> on_reset;
};

// Returns the UI to the state init_ui_plugin left, keeping the root and the
// singletons on it. Returns false when there is no UI context to reset.
//
// Every widget in both collections dies, along with the call-site registry,
// child links, scroll and drag state, the modal stack, toasts, the tooltip,
// focus and pointer state, deferred work, and the text caches. Non-UI
// entities, input and resolution singletons, loaded fonts, and the ECS
// session itself stay put, so this composes with a resolution change rather
// than replacing reset_for_new_session(). Call it between frames.
template <typename InputAction>
bool reset_ui_session(const UISessionReset &options = {}) {
  auto &ui_coll = UICollectionHolder::get().collection;
  auto &default_coll = EntityHelper::get_default_collection();
  ui_coll.merge_entity_arrays();
  default_coll.merge_entity_arrays();

  auto *context = EntityHelper::get_singleton_cmp<UIContext<InputAction>>();
  if (!context)
    return false;
  const EntityID root_id =
      EntityHelper::get_singleton<UIContext<InputAction>>().get().id;

  if (options.styling)
    restore_ui_styling(*options.styling);
  else
    imm::ThemeDefaults::get().begin_frame();
  context->reset();
  context->theme = imm::ThemeDefaults::get().theme;

  std::unordered_set<EntityID> keep{root_id};
  if (auto *toasts = EntityHelper::has_singleton<toast::ToastRoot>()
                          ? EntityHelper::get_singleton_cmp<toast::ToastRoot>()
                          : nullptr;
      toasts && toasts->entity_id >= 0)
    keep.insert(toasts->entity_id);
  if (auto *modals = EntityHelper::has_singleton<modal::ModalRoot>()
                          ? EntityHelper::get_singleton_cmp<modal::ModalRoot>()
                          : nullptr) {
    modals->modal_stack.clear();
    modals->modal_sequence = 0;
  }

  imm::clear_existing_ui_elements();
  imm::imm_instance_stack.clear();
  imm::ui_build_frame = 0;
  for (EntityCollection *coll : {&default_coll, &ui_coll}) {
    for (const auto &entity : coll->get_entities())
      if (entity && !keep.contains(entity->id) &&
          entity->has<UIComponent>())
        entity->cleanup = true;
  }
  // The root is shared by both collections in split mode; cleanup() on each
  // is what the second-resolution crash taught us to order, not skip.
  default_coll.cleanup();
  ui_coll.cleanup();

  for (EntityID id : keep) {
    auto opt = UICollectionHolder::getEntityForID(id);
    if (opt.valid() && opt.asE().has<UIComponent>()) {
      auto &component = opt.asE().get<UIComponent>();
      component.children.clear();
      component.was_rendered_to_screen = false;
    }
  }
  if (auto *drag = EntityHelper::get_singleton_cmp<DragGroupState>()) {
    drag->reset_drag();
    drag->events.clear();
  }
  if (auto *mapping = EntityHelper::get_singleton_cmp<UIEntityMappingCache>())
    mapping->components.clear();
  if (auto *tooltip = EntityHelper::get_singleton_cmp<TooltipState>()) {
    tooltip->hovered = -1;
    tooltip->elapsed = 0.f;
    tooltip->showing = -1;
    tooltip->anchor = {};
    tooltip->text.clear();
    tooltip->font_size.reset();
  }
  if (auto *fonts = EntityHelper::get_singleton_cmp<FontManager>())
    fonts->active_font = UIComponent::DEFAULT_FONT;
  if (auto *cache = EntityHelper::get_singleton_cmp<TextMeasureCache>())
    cache->clear();
  measure_memo::invalidate();
  detail::wrap_memo::clear();
  text_stroke::clear_cache();
  text_effect::clear_cache();
  blur_requests().clear();
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
  testing::VisibleTextRegistry::instance().clear();
  testing::test_input::reset_all();
#endif
  if (options.on_reset)
    options.on_reset();
  return true;
}

} // namespace ui
} // namespace afterhours
