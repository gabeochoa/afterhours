#pragma once

// Whole-world reset for process reuse. The host still owns its app state
// (rebuild in on_reset), process globals, files, threads, and system state;
// styling globals revert to defaults, so snapshot per-screen overrides.

#include <functional>
#include <map>
#include <optional>
#include <string>

#include "../../capture.h"
#include "../../measure_memo.h"
#include "inline_objects.h"
#include "text_effects.h"
#include "text_stroke.h"
#include "utilities.h"
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
#include "../e2e_testing/test_input.h"
#include "../e2e_testing/visible_text.h"
#endif

namespace afterhours {
namespace ui {

struct WorldReset {
  bool keep_fonts = true;
  bool keep_inline_objects = true;
  bool keep_resolution = true;
  std::function<void()> on_reset;
};

template <typename InputAction>
Entity &reset_world(const WorldReset &options = {}) {
  std::map<std::string, Font> fonts;
  if (auto *fm = EntityHelper::has_singleton<FontManager>()
                     ? EntityHelper::get_singleton_cmp<FontManager>()
                     : nullptr) {
    if (options.keep_fonts) {
      fonts = fm->fonts;
    } else {
      // Through the manager, so an aliased face is freed once.
      std::vector<std::string> names;
      for (const auto &[name, font] : fm->fonts)
        if (name != UIComponent::DEFAULT_FONT &&
            name != UIComponent::SYMBOL_FONT &&
            name != UIComponent::UNSET_FONT)
          names.push_back(name);
      for (const std::string &name : names)
        fm->unload_font(name);
    }
  }
  std::optional<window_manager::Resolution> resolution;
  if (options.keep_resolution)
    if (auto *pcr =
            EntityHelper::has_singleton<
                window_manager::ProvidesCurrentResolution>()
                ? EntityHelper::get_singleton_cmp<
                      window_manager::ProvidesCurrentResolution>()
                : nullptr)
      resolution = pcr->current_resolution;

  // Caches first, while the entities they name still exist.
  imm::clear_existing_ui_elements();
  imm::imm_instance_stack.clear();
  imm::ui_build_frame = 0;
  if (!options.keep_inline_objects)
    inline_object_registry().clear();
  measure_memo::invalidate();
  detail::wrap_memo::clear();
  text_stroke::clear_cache();
  text_effect::clear_cache();
  blur_requests().clear();
  capture::clear();
  imm::ThemeDefaults::get().begin_frame();
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
  testing::VisibleTextRegistry::instance().clear();
  testing::test_input::reset_all();
#endif

  auto &ui_coll = UICollectionHolder::get().collection;
  auto &default_coll = EntityHelper::get_default_collection();
  ui_coll.reset_for_new_session();
  if (&default_coll != &ui_coll)
    default_coll.reset_for_new_session();

  Entity &root = init_ui_plugin<InputAction>();
  if (!fonts.empty())
    if (auto *fm = EntityHelper::get_singleton_cmp<FontManager>()) {
      fm->fonts = std::move(fonts);
      fm->active_font = UIComponent::DEFAULT_FONT;
    }
  if (resolution) {
    root.addComponent<window_manager::ProvidesCurrentResolution>(*resolution);
    ui_coll.registerSingleton<window_manager::ProvidesCurrentResolution>(root);
    EntityHelper::registerSingleton<
        window_manager::ProvidesCurrentResolution>(root);
  }
  if (options.on_reset)
    options.on_reset();
  return root;
}

} // namespace ui
} // namespace afterhours
