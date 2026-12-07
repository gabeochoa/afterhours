// raylib_hidden_window_test.cpp
// R-137 raylib wiring: RunConfig::start_hidden reaches the raylib run loop,
// and hide/show go through raylib's FLAG_WINDOW_HIDDEN state calls while
// recording the hidden state. Headless, so there is no window to actually
// hide: this proves the record/wiring path, not that a real window stays
// off screen. Real window visibility still needs a human check.

#include <afterhours/src/graphics.h>

#include <cstdio>

namespace g = afterhours::graphics;

static_assert(::raylib::FLAG_WINDOW_HIDDEN == 0x00000080,
              "raylib hidden flag value the run loop ORs into config flags");

static int checks = 0, failures = 0;
static void check(bool c, const char *m) {
  ++checks;
  if (!c) {
    ++failures;
    std::fprintf(stderr, "FAIL: %s\n", m);
  }
}

int main() {
  int frames = 0;
  g::RunConfig cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 64;
  cfg.height = 48;
  cfg.start_hidden = true;
  cfg.frame = [&] {
    ++frames;
    check(!g::window_is_hidden(),
          "headless has no window to hide, start_hidden is not claimed");
    g::hide_window();
    check(g::window_is_hidden(), "hide_window records hidden");
    g::show_window();
    check(!g::window_is_hidden(), "show_window records visible");
    g::request_quit();
  };
  g::run(cfg);
  check(frames == 1, "frame ran");
  check(!g::window_is_hidden(), "shown state survives the run");
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures ? 1 : 0;
}
