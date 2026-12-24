#pragma once

// Optional UI/audio bridge: UISoundPlugin<MyAction>("ui_tick", "ui_click").
// Hover is a hot_id change; HasClickListener::down preserves release and keyboard clicks after active_id clears.
// Focus movement is silent. Requests use the default collection, which playback iterates.

#include <set>
#include <string>
#include <vector>

#include "../core/base_component.h"
#include "../core/system.h"
#include "../ecs.h"
#include "../plugin.h"
#include "sound_system.h"
#include "ui/context.h"

namespace afterhours {

namespace ui_sound {

struct Config {
  bool enabled = true;
  std::string hover_sound;
  std::string click_sound;
  // Hot also includes drag, text, and Hoverable; default to clicks.
  bool hover_requires_click_listener = true;
};

// Empty names inherit the config.
struct HasUISounds : BaseComponent {
  std::string hover_sound;
  std::string click_sound;
  bool muted = false;
};

namespace detail {


inline std::string sound_for(const Entity &e, const std::string &fallback,
                             bool hover) {
  const HasUISounds *own =
      e.has<HasUISounds>() ? &e.get<HasUISounds>() : nullptr;
  if (own && own->muted)
    return {};
  const std::string &specific =
      own ? (hover ? own->hover_sound : own->click_sound) : fallback;
  return specific.empty() ? fallback : specific;
}

}

// Run after HandleClicks.
template <typename InputAction> struct EmitUISounds : System<> {
  Config config;
  // Test fallback; a singleton wins.
  ui::UIContext<InputAction> *context = nullptr;

  EmitUISounds() = default;
  explicit EmitUISounds(Config cfg) : config(std::move(cfg)) {}

  bool should_iterate() const override { return false; }

  void once(float) override {
    // Look up each frame so a rebuilt root cannot leave a dead context.
    if (auto *found =
            EntityHelper::get_singleton_cmp<ui::UIContext<InputAction>>())
      context = found;
    emit();
  }

  void emit() {
    if (!context)
      return;
    const EntityID hot = context->hot_id;
    if (!config.enabled) {
      // Track while muted so unmuting does not announce a parked cursor.
      last_hot_ = hot;
      return;
    }

    if (hot != last_hot_) {
      last_hot_ = hot;
      emit_hover(hot);
    }
    emit_clicks();
  }

  [[nodiscard]] std::size_t pooled_requests() const { return pool_.size(); }

private:
  void emit_hover(EntityID hot) {
    if (hot == context->ROOT || hot == context->FAKE)
      return;
    if (context->pointer_is_owned_externally())
      return;
    OptEntity opt = ui::UICollectionHolder::getEntityForID(hot);
    if (!opt.has_value())
      return;
    const Entity &e = opt.asE();
    // Hit resolution keeps disabled widgets hot.
    if (ui::is_disabled(e))
      return;
    if (config.hover_requires_click_listener &&
        !e.has<ui::HasClickListener>())
      return;
    request(detail::sound_for(e, config.hover_sound, true));
  }

  void emit_clicks() {
    // Trays can fire sibling listeners; identical names collapse.
    std::set<std::string> played;
    for (const auto &e :
         ui::UICollectionHolder::get().collection.get_entities()) {
      if (!e || e->cleanup || !e->has<ui::HasClickListener>())
        continue;
      if (!e->get<ui::HasClickListener>().down)
        continue;
      const std::string name = detail::sound_for(*e, config.click_sound, false);
      if (name.empty() || !played.insert(name).second)
        continue;
      request(name);
    }
  }

  void request(const std::string &name) {
    if (name.empty())
      return;
    // Handles, not recycled ids.
    for (EntityHandle handle : pool_) {
      OptEntity opt = EntityHelper::resolve(handle);
      if (opt.has_value() && !opt.asE().cleanup &&
          !opt.asE().has<sound_system::PlaySoundRequest>()) {
        opt.asE().addComponent<sound_system::PlaySoundRequest>(name);
        return;
      }
    }
    Entity &e = EntityHelper::createEntity();
    e.addComponent<sound_system::PlaySoundRequest>(name);
    pool_.push_back(EntityHelper::handle_for(e));
  }

  EntityID last_hot_ = -1;
  std::vector<EntityHandle> pool_;
};

}

// The extra playback system is safe: whichever runs first removes each request.
template <typename InputAction> struct UISoundPlugin {
  ui_sound::Config config{};
  bool play_in_same_frame = true;

  UISoundPlugin() = default;
  UISoundPlugin(std::string hover, std::string click) {
    config.hover_sound = std::move(hover);
    config.click_sound = std::move(click);
  }
  explicit UISoundPlugin(ui_sound::Config cfg) : config(std::move(cfg)) {}

  void install(PluginContext &ctx) const {
    ctx.add_system(
        Stage::PostUpdate,
        std::make_unique<ui_sound::EmitUISounds<InputAction>>(config));
    if (play_in_same_frame)
      ctx.add_system(
          Stage::PostUpdate,
          std::make_unique<sound_system::SoundPlaybackSystem>());
  }
};

}
