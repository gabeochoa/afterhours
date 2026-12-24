#pragma once

#include <functional>

#include "graphics.h"
#include "logging.h"

namespace afterhours::game {

// No UI setup. User init before setup; cleanup before user cleanup.
// Runner owns/ignores cfg.run.frame. Always 0: graphics::run is void.
struct Config {
  graphics::RunConfig run;
  std::function<void()> setup = nullptr;
  std::function<void(float)> update = nullptr;
  std::function<void()> draw = nullptr;
  std::function<void()> cleanup = nullptr;
  graphics::PlatformAPI::color_type clear_color{0, 0, 0, 255};
  bool clear = true;
  // 0 until close/quit; positive caps frames.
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

}
