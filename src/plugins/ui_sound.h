#pragma once

// Clicks and hovers, bound to PlaySoundRequest. Opt in or nothing happens:
// the UI has no idea this header exists, and no sound name is guessed.
//
//   PluginContext(systems)
//       .use(SoundPlugin{})
//       .use(UISoundPlugin<MyAction>{.hover_sound = "ui_tick",
//                                    .click_sound = "ui_click"});
//
// This is a bridge header in the shape ui_motion.h set, because neither side
// should learn about the other. src/plugins/ui/ doesn't include audio and
// tests/ui_boundary_check.sh keeps animation out of the UI core for the same
// reason; sound_system.h knows nothing about widgets. A game that wants the
// binding includes this, and a game that doesn't pays for neither.
//
// The appeal is honestly unproven. Kart's RFC asked for it (item 10), no
// second game has, and plenty of games would rather call the sound library
// from their own callbacks. What this saves is the edge detection, which is
// the part that's easy to get wrong in a way players hear immediately.
//
// HOW IT KNOWS. Hover comes from UIContext::hot_id changing, which
// ResolveHitTarget has already narrowed to the single topmost hit-testable
// element, so overlapping widgets can't both tick. Clicks come from
// HasClickListener::down, the flag HandleClicks sets on exactly the frame it
// fires a listener. Reading the mouse here instead would be worse in two
// ways. It would have to re-derive press-versus-release activation, drag
// parents, disabled widgets and input gates, and it would miss clicks
// anyway, because EndUIContextManager clears active_id on release before
// anything after the UI pass can see it. Going through `down` also means a
// keyboard WidgetPress clicks like a mouse press does, which is what a menu
// should do. Moving focus with the keyboard stays silent.
//
// Requests go on entities in the default collection, never on the widget.
// SoundPlaybackSystem iterates the default collection and UI entities live
// in their own, so a request attached to a button would sit there unplayed
// -- the same shape as the toast collection bug. Those request entities are
// pooled and reused once playback has taken the component off, so a long
// menu session doesn't leave an empty entity behind per hover.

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
  bool enabled = true; // nothing runs until you install it; this is the mute
  std::string hover_sound;
  std::string click_sound;
  // Hot resolves against click listeners, drag listeners, selectable text
  // and Hoverable. Ticking over a tooltip div or a paragraph gets old fast,
  // so by default only things you can click make a sound.
  bool hover_requires_click_listener = true;
};

// Per-widget overrides. Empty means "use the config's", so this is only
// worth adding where a widget differs -- a destructive button, a slider you
// don't want ticking, a row that plays its own thing.
struct HasUISounds : BaseComponent {
  std::string hover_sound;
  std::string click_sound;
  bool muted = false;
};

namespace detail {

inline const HasUISounds *overrides(const Entity &e) {
  return e.has<HasUISounds>() ? &e.get<HasUISounds>() : nullptr;
}

inline std::string sound_for(const Entity &e, const std::string &fallback,
                             bool hover) {
  const HasUISounds *own = overrides(e);
  if (own && own->muted)
    return {};
  const std::string &specific =
      own ? (hover ? own->hover_sound : own->click_sound) : fallback;
  return specific.empty() ? fallback : specific;
}

} // namespace detail

// One system, run once after the UI pass. UISoundPlugin below puts it in
// PostUpdate with a playback system behind it; register it by hand if your
// loop is arranged differently, as long as HandleClicks has already run.
template <typename InputAction> struct EmitUISounds : System<> {
  Config config;
  // Assigned directly by tests, which can't register a context singleton per
  // harness. Left null, the system looks the singleton up.
  ui::UIContext<InputAction> *context = nullptr;

  EmitUISounds() = default;
  explicit EmitUISounds(Config cfg) : config(std::move(cfg)) {}

  bool should_iterate() const override { return false; }

  void once(float) override {
    // Looked up every frame rather than cached, so a rebuilt UI root
    // doesn't leave this pointing at a dead context. An assigned context
    // only stands in when there's no singleton.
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
      // Track hover while muted, so unmuting under a parked cursor doesn't
      // tick at a widget nobody just arrived on.
      last_hot_ = hot;
      return;
    }

    if (hot != last_hot_) {
      last_hot_ = hot;
      emit_hover(hot);
    }
    emit_clicks();
  }

  // How many request entities this system has had to make. Worth seeing in a
  // test or a debug panel, since it should settle at the most sounds you've
  // had in flight at once.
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
    // ResolveHitTarget doesn't exclude disabled widgets, so a greyed-out
    // button can still be hot. HandleClicks refuses to fire it; match that.
    if (ui::is_disabled(e))
      return;
    if (config.hover_requires_click_listener &&
        !e.has<ui::HasClickListener>())
      return;
    request(detail::sound_for(e, config.hover_sound, true));
  }

  void emit_clicks() {
    // More than one listener can be down in a frame -- a tray marks its
    // selection as well as itself. Two copies of the same click is just a
    // louder click, so identical names collapse.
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
    // Handles, not ids: a freed id gets recycled, and the pool shouldn't
    // end up attaching sounds to whatever entity took the number.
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

} // namespace ui_sound

// Installs the emit system in PostUpdate, which is after the UI bridges
// wherever ui::setup put them, and a SoundPlaybackSystem right behind it so
// a click isn't a frame late. That second playback system is safe next to
// SoundPlugin's: playback removes the request component, so whichever runs
// first takes it and the other sees nothing.
template <typename InputAction> struct UISoundPlugin {
  ui_sound::Config config{};
  bool play_in_same_frame = true;

  // Convenience for the usual case, so a caller doesn't have to spell Config.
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

} // namespace afterhours
