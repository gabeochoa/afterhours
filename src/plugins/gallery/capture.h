#pragma once

#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "../../graphics.h"
#include "../../random_engine.h"
#include "../animation/instant.h"
#include "shell.h"

namespace afterhours {
namespace gallery {

struct CaptureResolution {
  int width = 1280;
  int height = 720;
  std::string label = "720p";
};

template <typename InputAction> struct CaptureSetup {
  Host<InputAction> &host;
  Navigator<InputAction> &navigator;
};

// One named stop on a tour. The seed lands before the screen is created, so
// a screen that rolls in its constructor rolls the same way every run, and
// setup runs after the reset and before settling.
template <typename InputAction> struct TourStop {
  std::string screen;
  std::string name;
  std::function<void(CaptureSetup<InputAction> &)> setup;
  int settle_frames = 0;
  std::optional<std::uint32_t> seed;
};

struct CaptureResult {
  std::string screen;
  std::string name;
  std::string label;
  std::filesystem::path file;
  int width = 0;
  int height = 0;
  std::uint32_t seed = 0;
  bool ok = false;
  std::string error;
};

template <typename InputAction> struct CaptureOptions {
  std::filesystem::path output_dir = "output";
  std::vector<CaptureResolution> resolutions{{1280, 720, "720p"}};
  // Empty captures every screen in name order.
  std::vector<TourStop<InputAction>> tour;
  int settle_frames = 8;
  float dt = 1.f / 60.f;
  bool instant_animations = true;
  bool hud = true;
  std::uint32_t seed = 1;
  ui::UISessionReset reset;
  // Files, custom input singletons, fonts that aren't per-screen.
  std::function<void()> on_init;
  // App systems the screens need beyond UI, toast and modal.
  std::function<void(SystemManager &)> add_systems;
};

// Captures screens to PNGs in one headless graphics session, resizing the
// render target between resolutions rather than tearing the backend down.
// The harness owns graphics: call it before graphics::init, and it shuts
// the backend down when it's done. A stop that names no screen, or a
// resolution that can't be a texture, comes back as a failed result while
// the rest of the tour still runs.
template <typename InputAction>
std::vector<CaptureResult>
capture_gallery(Gallery &screens,
                const CaptureOptions<InputAction> &options = {}) {
  std::vector<TourStop<InputAction>> tour = options.tour;
  if (tour.empty())
    for (const std::string &name : screens.names())
      tour.push_back({.screen = name});
  std::vector<CaptureResult> results;
  const auto fail_all = [&](const std::string &why) {
    for (const auto &res : options.resolutions)
      for (const auto &stop : tour)
        results.push_back({.screen = stop.screen,
                           .name = stop.name.empty() ? stop.screen : stop.name,
                           .label = res.label,
                           .width = res.width,
                           .height = res.height,
                           .seed = stop.seed.value_or(options.seed),
                           .error = why});
    return results;
  };
  if (tour.empty() || options.resolutions.empty())
    return fail_all("nothing to capture");

  const CaptureResolution &first = options.resolutions.front();
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = std::max(1, first.width);
  config.height = std::max(1, first.height);
  config.title = "Gallery capture";
  if (!graphics::init(config))
    return fail_all("graphics::init failed");
  if (options.on_init)
    options.on_init();
  std::filesystem::create_directories(options.output_dir);

  Host<InputAction> host(screens, options.reset);
  SystemManager systems;
  if (!EntityHelper::has_singleton<ui::UIContext<InputAction>>())
    ui::init_ui_plugin<InputAction>();
  if (!EntityHelper::has_singleton<
          window_manager::ProvidesCurrentResolution>()) {
    Entity &root = EntityHelper::get_singleton<ui::UIContext<InputAction>>();
    window_manager::add_singleton_components(
        root, {config.width, config.height}, 60);
  }
  if (!EntityHelper::has_singleton<input::InputCollector>())
    input::add_singleton_components(EntityHelper::createEntity(),
                                    ui::default_keymap<InputAction>());
  toast::enforce_singletons(systems);
  modal::enforce_singletons(systems);
  input::register_update_systems(systems);
  toast::register_update_systems(systems);
  modal::register_update_systems<InputAction>(systems);
  if (options.add_systems)
    options.add_systems(systems);
  auto navigator = std::make_unique<Navigator<InputAction>>(&host);
  navigator->handle_keys = false;
  Navigator<InputAction> *nav = navigator.get();
  auto hud = std::make_unique<HUD<InputAction>>(&host);
  hud->visible = options.hud;
  ui::register_before_ui_updates<InputAction>(systems);
  systems.register_update_system(
      std::make_unique<ScreenSystem<InputAction>>(&host));
  systems.register_update_system(std::move(navigator));
  systems.register_update_system(std::move(hud));
  ui::register_after_ui_updates<InputAction>(systems);
  toast::register_layout_systems<InputAction>(systems);
  ui::register_batched_render_systems<InputAction>(systems);

  const bool was_instant = motion::is_instant();
  motion::set_instant(options.instant_animations);
  for (const CaptureResolution &res : options.resolutions) {
    if (res.width <= 0 || res.height <= 0 ||
        !graphics::resize_render_target(res.width, res.height, 1)) {
      for (const auto &stop : tour)
        results.push_back(
            {.screen = stop.screen,
             .name = stop.name.empty() ? stop.screen : stop.name,
             .label = res.label,
             .width = res.width,
             .height = res.height,
             .seed = stop.seed.value_or(options.seed),
             .error = "resolution can't be a render target"});
      continue;
    }
    EntityHelper::get_singleton_cmp<window_manager::ProvidesCurrentResolution>()
        ->current_resolution = {res.width, res.height};
    for (const TourStop<InputAction> &stop : tour) {
      CaptureResult result{.screen = stop.screen,
                           .name = stop.name.empty() ? stop.screen : stop.name,
                           .label = res.label,
                           .width = res.width,
                           .height = res.height,
                           .seed = stop.seed.value_or(options.seed)};
      result.file = options.output_dir /
                    std::format("{}_{}.png", result.name, res.label);
      RandomEngine::get().set_seed(result.seed);
      nav->visible = false;
      if (!host.show(stop.screen)) {
        result.error = "no such screen";
        results.push_back(std::move(result));
        continue;
      }
      CaptureSetup<InputAction> setup{host, *nav};
      if (stop.setup)
        stop.setup(setup);
      const int frames =
          stop.settle_frames > 0 ? stop.settle_frames : options.settle_frames;
      for (int frame = 0; frame < std::max(1, frames); ++frame) {
        graphics::begin_frame();
        graphics::clear_background(
            ui::imm::ThemeDefaults::get().theme.background);
        systems.run(options.dt);
        graphics::end_frame();
      }
      result.ok = graphics::capture_frame(result.file);
      if (!result.ok)
        result.error = "capture_frame failed";
      results.push_back(std::move(result));
    }
  }
  motion::set_instant(was_instant);
  graphics::shutdown();
  return results;
}

} // namespace gallery
} // namespace afterhours
