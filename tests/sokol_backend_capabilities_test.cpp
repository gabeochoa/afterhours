// Sokol's headless run creates its own device, which is the whole
// difference from raylib's. Own process, because Metal won't re-initialise
// and this test needs the one session it gets.

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_VULKAN) && \
    !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_SOKOL
#endif

#include <afterhours/src/graphics.h>
#include <afterhours/src/backends/sokol/drawing_helpers.h>

#include <cstdio>
#include <optional>
#include <string>

namespace g = afterhours::graphics;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

int main() {
  const auto before = g::capabilities();
  check(before.backend == "sokol" && !before.initialized,
        "no session before anything runs");
  check(!before.real_text_metrics.available(),
        "and no fontstash context to measure with");

  g::Config windowed;
  windowed.width = 64;
  windowed.height = 48;
  const auto refused = g::try_init(windowed);
  check(!refused &&
            refused.error().kind == g::InitFailure::Kind::UnsupportedMode,
        "windowed init is refused by name");
  check(!refused &&
            refused.error().message.find("graphics::run") != std::string::npos,
        "and points at run()");

  int inits = 0, frames = 0, cleanups = 0;
  std::optional<g::InitFailure> failure;
  std::optional<g::BackendCapabilities> at_init, after_font;
  g::RunConfig cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 64;
  cfg.height = 48;
  // The same requirements raylib's run() refuses. Here they're met,
  // because the device and the target both exist before init() runs.
  cfg.requirements = g::BackendRequirements::offscreen_test();
  cfg.on_init_failure = [&](const g::InitFailure &f) { failure = f; };
  cfg.init = [&] {
    inits++;
    at_init = g::capabilities();
    const afterhours::Font font = afterhours::load_font_from_file(
        AFTERHOURS_TEST_FIXTURES "/AtkinsonHyperlegible-Regular.ttf");
    check(font.id != FONS_INVALID, "the fixture font loads");
    after_font = g::capabilities();
  };
  cfg.frame = [&] {
    frames++;
    g::begin_frame();
    afterhours::draw_rectangle(RectangleType{0, 0, 64, 48},
                               afterhours::Color{0, 255, 0, 255});
    g::end_frame();
    const auto capture =
        afterhours::capture_render_texture_rgba(g::get_render_texture());
    check(capture && capture->pixels.size() >= 4 && capture->pixels[1] > 249,
          "the target the report promised holds the green we drew");
    g::request_quit();
  };
  cfg.cleanup = [&] { cleanups++; };
  g::run(cfg);

  if (failure && failure->kind != g::InitFailure::Kind::RequirementsUnmet) {
    // No Metal device here. That's a fine answer as long as the caller
    // gets it instead of a quieter session, and nothing of theirs ran.
    check(failure->kind == g::InitFailure::Kind::DeviceCreationFailed ||
              failure->kind == g::InitFailure::Kind::OffscreenTargetFailed,
          "no device here, and the refusal says so: " + failure->message);
    check(inits == 0 && frames == 0 && cleanups == 0,
          "none of the caller's callbacks ran");
    std::printf("no Metal device on this machine; %d/%d checks passed\n",
                checks_passed, checks_run);
    return checks_passed == checks_run ? 0 : 1;
  }
  check(!failure, "the required offscreen run wasn't refused" +
                      std::string(failure ? ": " + failure->message : ""));
  check(inits == 1 && frames == 1 && cleanups == 1, "the run happened");
  check(at_init && at_init->gpu.available() &&
            at_init->offscreen_render.available() &&
            !at_init->window.available(),
        "a device and a target, with no window: " +
            (at_init ? g::describe(*at_init) : std::string{}));
  check(at_init && at_init->display == g::DisplayMode::Headless,
        "in the mode that was asked for");
  check(at_init && !at_init->real_text_metrics.available(),
        "text isn't real until a font exists");
  check(after_font && after_font->real_text_metrics.available(),
        "and the report notices the font arriving");
  check(!g::capabilities().initialized, "run() shut the device down");

  g::Config again;
  again.display = g::DisplayMode::Headless;
  again.width = 64;
  again.height = 48;
  const auto second = g::try_init(again);
  check(!second && second.error().kind ==
                       g::InitFailure::Kind::ReinitializationRefused,
        "a second session is refused by name, not handed a dead target");

  std::printf("%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
