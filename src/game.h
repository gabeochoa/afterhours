#pragma once

#include <functional>

#include "graphics.h"
#include "logging.h"

namespace afterhours::game {

// One-call runner for a raw-draw game: window, frame loop, fixed-step
// updates, clear + draw, and quit are owned here. ECS games tick their
// SystemManager from `update`; there is deliberately no subclass to
// override and no UI setup (that is ui::run's job).
//
// `cfg.run.init`/`cfg.run.cleanup`, when set, chain with `setup`/`cleanup`
// (user init first, then setup; cleanup first, then user cleanup).
// `cfg.run.frame` is owned by the runner and ignored when set (logged once).
//
// Returns 0 unconditionally (a main()-style signature for `return
// game::run(...)`; graphics::run is void so no backend failure propagates).
//
//     return game::run({.run = {.title = "pong"},
//                       .setup = [&] { /* create entities */ },
//                       .update = [&](float dt) { systems.run(dt); },
//                       .draw = [&] { /* draw the world */ }});
struct Config {
  graphics::RunConfig run;
  std::function<void()> setup = nullptr;
  // Called once per sim step; RunConfig::fixed_dt/sim_steps pick the step.
  std::function<void(float)> update = nullptr;
  // Called once per frame inside begin_drawing/end_drawing, after the clear.
  std::function<void()> draw = nullptr;
  std::function<void()> cleanup = nullptr;
  graphics::PlatformAPI::color_type clear_color{0, 0, 0, 255};
  bool clear = true;
  // 0 runs until the window closes or graphics::request_quit(); >0 also
  // stops after that many frames, which is how headless tests drive it.
  int max_frames = 0;
};

inline int run(Config cfg) {
  int frames = 0;
  auto user_init = cfg.run.init;
  auto user_cleanup = cfg.run.cleanup;
  if (cfg.run.frame) {
    log_warn("game::run owns the frame loop; cfg.run.frame is ignored");
  }
  graphics::RunConfig rc = cfg.run;
  rc.init = [user_init, cfg] {
    if (user_init) user_init();
    if (cfg.setup) cfg.setup();
  };
  rc.cleanup = [user_cleanup, cfg] {
    if (cfg.cleanup) cfg.cleanup();
    if (user_cleanup) user_cleanup();
  };
  rc.frame = [cfg, &frames] {
    const float dt = graphics::get_frame_time();
    for (int step = 0; step < cfg.run.step_count(); ++step)
      if (cfg.update) cfg.update(cfg.run.step_dt(dt));

    // Direct-to-window bracket both backends expose; the offscreen
    // begin_frame/end_frame pair belongs to graphics::init apps.
    graphics::begin_drawing();
    if (cfg.clear) graphics::clear_background(cfg.clear_color);
    if (cfg.draw) cfg.draw();
    graphics::end_drawing();

    if (cfg.max_frames > 0 && ++frames >= cfg.max_frames)
      graphics::request_quit();
  };
  graphics::run(rc);
  return 0;
}

} // namespace afterhours::game
