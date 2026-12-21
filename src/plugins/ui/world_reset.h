#pragma once

// Tear a world down and build another in the same process (hanabi #647).
//
// A batched runner was the obvious next step for a large suite and the one
// Hanabi rejected: starting the binary costs about 22ms of exec, 20ms of
// Metal device creation and roughly 130ms when twelve processes ask at
// once, plus fonts and the settle, and none of it could be amortised
// safely because a second script would inherit entities, singletons, glyph
// atlases and wrap memos with no API promising to clear them. A suite that
// is fast because scripts can see each other is not a suite.
//
// This is the whole world, not a UI session: both collections go through
// reset_for_new_session(), so every entity, singleton, index, slot and id
// from the old world is gone, and the UI plugin is initialised again on a
// fresh root. The graphics device is not touched -- keeping it is the
// point, and the device is not the state that leaks. Loaded fonts and their
// atlases are carried over by default for the same reason; inline-object
// textures too, each switchable off.
//
// What remains the host's, stated rather than discovered: its own
// singletons and settings (rebuild them in on_reset), cached environment
// reads and other process globals of its own, files a script wrote, threads
// and sockets, and any SystemManager it built -- systems are code, and a
// system holding state between frames holds it across this too. Styling
// globals revert to the app default; an app that overwrote UIStylingDefaults
// per screen should snapshot and restore them itself until the UI session
// reset's styling snapshot lands, at which point this should take one.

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
  // Faces and atlases already on the device. Off unloads everything but the
  // defaults the fresh plugin loads, for a script that must prove its own
  // font loading.
  bool keep_fonts = true;
  bool keep_inline_objects = true;
  // The window did not change size because a script ended.
  bool keep_resolution = true;
  // Before anything dies, for host state that has to let go of entities.
  std::function<void()> before_reset;
  // After the fresh root exists: app singletons, settings, an input
  // collector, whatever init does besides the UI plugin.
  std::function<void()> on_reset;
};

template <typename InputAction>
Entity &reset_world(const WorldReset &options = {}) {
  if (options.before_reset)
    options.before_reset();

  std::map<std::string, Font> fonts;
  if (auto *fm = EntityHelper::has_singleton<FontManager>()
                     ? EntityHelper::get_singleton_cmp<FontManager>()
                     : nullptr) {
    if (options.keep_fonts) {
      fonts = fm->fonts;
    } else {
      // Unload through the manager so a face aliased under several names is
      // freed once; the defaults are the fresh plugin's to load again.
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

  // Registries and caches first, while the entities they name still exist
  // to be marked, then the collections themselves.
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
