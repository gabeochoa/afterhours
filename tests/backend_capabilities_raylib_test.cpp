// Raylib's two headless paths make different promises, and only one of
// them renders. This pins both, plus the run that shouldn't start.

#ifndef AFTER_HOURS_USE_RAYLIB
#define AFTER_HOURS_USE_RAYLIB
#endif

#include <afterhours/src/graphics.h>

#include <cstdio>
#include <filesystem>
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
  // A required offscreen test landing in run(headless) used to run its
  // frames and pass them. Now it doesn't start.
  int inits = 0, frames = 0, cleanups = 0;
  std::optional<g::InitFailure> refusal;
  g::RunConfig required;
  required.display = g::DisplayMode::Headless;
  required.requirements = g::BackendRequirements::offscreen_test();
  required.on_init_failure = [&](const g::InitFailure &failure) {
    refusal = failure;
  };
  required.init = [&] { inits++; };
  required.frame = [&] {
    frames++;
    g::request_quit();
  };
  required.cleanup = [&] { cleanups++; };
  g::run(required);
  check(refusal.has_value(), "run() refuses what it can't provide");
  check(refusal && refusal->kind == g::InitFailure::Kind::RequirementsUnmet,
        "by name");
  check(refusal && refusal->message.find("no GL context") != std::string::npos,
        "saying why, and where the offscreen path is: " +
            (refusal ? refusal->message : std::string{}));
  check(inits == 0 && frames == 0 && cleanups == 0,
        "and none of the caller's callbacks ran");
  check(!g::capabilities().initialized, "the refused run left no session");

  // Without requirements, the same run works as it always has.
  std::optional<g::BackendCapabilities> in_frame;
  g::RunConfig plain;
  plain.display = g::DisplayMode::Headless;
  plain.frame = [&] {
    in_frame = g::capabilities();
    g::request_quit();
  };
  g::run(plain);
  check(in_frame && in_frame->backend == "raylib", "the plain run starts");
  check(in_frame && in_frame->display == g::DisplayMode::Headless,
        "headless, as asked");
  check(in_frame && !in_frame->window.available() &&
            !in_frame->gpu.available() &&
            !in_frame->offscreen_render.available(),
        "with no window, context, or target: " +
            (in_frame ? g::describe(*in_frame) : std::string{}));
  check(in_frame && in_frame->real_text_metrics.available(),
        "though glyph advances don't need a context");
  check(in_frame && !in_frame->synthetic_input.available(),
        "and this build has no injector");

  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 64;
  cfg.height = 48;
  cfg.target_fps = 0;
  const auto invalid = g::try_init(cfg);
  check(!invalid &&
            invalid.error().kind == g::InitFailure::Kind::InvalidConfig,
        "a zero target fps is a bad config");

  cfg.target_fps = 60;
  const auto got = g::try_init(cfg, g::BackendRequirements::offscreen_test());
  if (!got) {
    // No GPU on this machine is a fine answer, as long as it's the answer
    // the caller gets instead of a quieter session.
    check(got.error().kind == g::InitFailure::Kind::DeviceCreationFailed ||
              got.error().kind ==
                  g::InitFailure::Kind::OffscreenTargetFailed,
          "no offscreen context here, and the refusal says so: " +
              got.error().message);
    std::printf("no offscreen GL on this machine; %d/%d checks passed\n",
                checks_passed, checks_run);
    return checks_passed == checks_run ? 0 : 1;
  }
  check(got->gpu.available() && got->offscreen_render.available(),
        "init() is where the context and target come from");
  check(!got->window.available(), "still with no window");
  check(!got->audio.available(), "and no audio device, which nobody asked for");
  check(got->real_text_metrics.available(), "real text metrics");

  // The target isn't a claim; it holds pixels.
  g::begin_frame();
  g::clear_background(::raylib::Color{255, 0, 0, 255});
  g::end_frame();
  const auto png = std::filesystem::temp_directory_path() /
                   "afterhours-capabilities-raylib.png";
  check(g::capture_frame(png) && std::filesystem::file_size(png) > 0,
        "the offscreen target reads back to a PNG");
  std::filesystem::remove(png);
  g::shutdown();
  check(!g::capabilities().initialized, "shutdown ends the session");

  check(g::init(cfg), "the old bool spelling still works");
  check(g::capabilities().offscreen_render.available(),
        "and makes the same target");
  g::shutdown();

  std::printf("%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
