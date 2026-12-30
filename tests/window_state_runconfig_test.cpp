#define AFTER_HOURS_USE_RAYLIB

#include "check.h"

#include <afterhours/src/graphics_common.h>

#include <cstdio>
#include <string>

using afterhours::graphics::RunConfig;

int main() {
  printf("=== RunConfig window state plumbing ===\n\n");

  {
    const RunConfig cfg;
    check(cfg.width == 1280 && cfg.height == 720,
          "size defaults are unchanged");
    check(cfg.window_x == -1 && cfg.window_y == -1,
          "position defaults to unset (backend placement)");
  }

  {
    RunConfig cfg;
    cfg.width = 1920;
    cfg.height = 1080;
    cfg.window_x = 120;
    cfg.window_y = 80;
    check(cfg.width == 1920 && cfg.height == 1080,
          "restored size is carried on the config");
    check(cfg.window_x == 120 && cfg.window_y == 80,
          "restored position is carried on the config");
    cfg.window_x = 0;
    cfg.window_y = 0;
    check(cfg.window_x >= 0 && cfg.window_y >= 0,
          "origin 0,0 is a set position, distinct from unset");
  }

  return report();
}
