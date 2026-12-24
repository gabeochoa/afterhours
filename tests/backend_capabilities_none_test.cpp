// The none backend used to return false from graphics::init for every
// config, which left a logic-only test unable to tell an intended lack of
// GPU from a break. Built with e2e testing on, so synthetic input is a
// real yes here.

#define AFTER_HOURS_USE_NONE
#define FMT_HEADER_ONLY
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/plugins/e2e_testing/test_input.h>
#include <afterhours/src/plugins/sound_system.h>

#include <cstdio>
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
  check(before.backend == "none", "the backend names itself");
  check(!before.initialized && !before.display, "no session yet");
  check(!before.window.available() && !before.gpu.available() &&
            !before.offscreen_render.available(),
        "no window, GPU, or target to claim");
  check(!before.real_text_metrics.available() &&
            before.real_text_metrics.reason.find("estimated") !=
                std::string::npos,
        "text says it's an estimate");
  check(before.synthetic_input.available(),
        "the injector is compiled in and read");

  g::Config cfg;
  cfg.width = 320;
  cfg.height = 180;
  const auto windowed = g::try_init(cfg);
  check(!windowed, "a window is refused");
  check(!windowed &&
            windowed.error().kind == g::InitFailure::Kind::UnsupportedMode,
        "and refused by name");
  check(!windowed &&
            windowed.error().message.find("raylib or sokol") !=
                std::string::npos,
        "with somewhere to go");
  check(!g::capabilities().initialized, "the refusal left no session");

  g::Config broken = cfg;
  broken.display = g::DisplayMode::Headless;
  broken.width = 0;
  const auto invalid = g::try_init(broken);
  check(!invalid &&
            invalid.error().kind == g::InitFailure::Kind::InvalidConfig,
        "a zero-wide surface is a bad config on every backend");

  // The rendering test that shouldn't get to pass here.
  cfg.display = g::DisplayMode::Headless;
  const auto offscreen =
      g::try_init(cfg, g::BackendRequirements::offscreen_test());
  check(!offscreen, "required offscreen rendering fails on none");
  check(!offscreen && offscreen.error().kind ==
                          g::InitFailure::Kind::RequirementsUnmet,
        "as unmet requirements");
  check(!offscreen && offscreen.error().missing.size() == 2,
        "naming both the GPU and the target");
  check(!offscreen &&
            offscreen.error().message.find("gpu") != std::string::npos &&
            offscreen.error().message.find("offscreen") != std::string::npos,
        "in a message a test can print");
  check(!g::capabilities().initialized,
        "and the session it made is shut down again");

  g::BackendRequirements other_mode;
  other_mode.display = g::DisplayMode::Windowed;
  check(!g::try_init(cfg, other_mode),
        "a config and requirements that disagree don't reach the backend");

  check(g::init(cfg), "the old bool spelling still works");
  check(g::is_headless(), "and the session is headless");
  check(g::get_delta_time() > 0.f, "with a simulated delta");
  const auto live = g::capabilities();
  check(live.initialized && live.display == g::DisplayMode::Headless,
        "the report knows the session");
  check(g::describe(live).find("none headless") == 0,
        "and can say so in a line: " + g::describe(live));

  // Nothing here is cached at init.
  afterhours::set_measure_text_fn(
      [](const char *, float size, float) { return Vector2Type{size, size}; });
  check(g::capabilities().real_text_metrics.available(),
        "installing a measure function changes the answer");
  afterhours::set_measure_text_fn(nullptr);
  check(!g::capabilities().real_text_metrics.available(),
        "and removing it changes it back");

  afterhours::sound_system::set_audio_enabled(false);
  check(g::capabilities().audio.reason.find("switched off") !=
            std::string::npos,
        "the audio switch outranks the device");
  afterhours::sound_system::set_audio_enabled(true);
  check(g::capabilities().audio.reason.find("no audio device") !=
            std::string::npos,
        "until it's switched back on");

  g::BackendRequirements wants_text;
  wants_text.real_text_metrics = true;
  const auto unmet = g::check_requirements(wants_text);
  check(unmet && unmet->missing.size() == 1,
        "a caller can ask again halfway through");

  // Unknown isn't a yes. A backend that registered no report, or a
  // process with no backend at all, can't satisfy a requirement by
  // staying quiet about it.
  g::BackendCapabilities mystery;
  mystery.backend = "mystery";
  mystery.gpu = g::Capability::unknown("nobody reported it");
  g::BackendRequirements wants_gpu;
  wants_gpu.gpu = true;
  const auto unknown = g::check_requirements(wants_gpu, mystery);
  check(unknown && unknown->message.find("unknown") != std::string::npos,
        "unknown counts as missing, and says so");

  g::shutdown();
  check(!g::capabilities().initialized && !g::is_headless(),
        "shutdown ends the session");

  std::printf("%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
