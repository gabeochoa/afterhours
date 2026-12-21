#include <afterhours/src/window_events.h>

#include <cstdio>
#include <string>

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

int main() {
  using namespace afterhours::window_events;
  clear();

  check(take().empty(), "no event -> no spurious fire");
  check(!occluded(), "not occluded at startup");
  check(last_scale() == 0.f, "no scale reported yet");

  push({Type::Resized, 800, 600, 1.f});
  auto evs = take();
  check(evs.size() == 1 && evs[0].type == Type::Resized && evs[0].width == 800,
        "injected resize observed by app-side hook");
  check(take().empty(), "take drains the queue");

  push({Type::ScaleChanged, 800, 600, 2.f});
  evs = take();
  check(evs.size() == 1 && evs[0].type == Type::ScaleChanged &&
            evs[0].scale == 2.f,
        "injected scale change observed with new scale");
  check(last_scale() == 2.f, "last_scale polls the new backing scale");

  push({Type::Occluded, 800, 600, 2.f});
  check(occluded(), "occluded is pollable before take");
  evs = take();
  check(evs.size() == 1 && evs[0].type == Type::Occluded, "occlusion event");
  push({Type::Revealed, 800, 600, 2.f});
  check(!occluded(), "revealed clears pollable occlusion");
  take();

  push({Type::Suspended, 0, 0, 0.f});
  check(occluded(), "suspend counts as occluded");
  push({Type::Resumed, 0, 0, 0.f});
  check(!occluded(), "resume clears occlusion");
  check(take().size() == 2, "suspend/resume both queued in order");

  // Focus, activation and exposure, and the wake that comes with them.
  clear();
  afterhours::frame_loop::reset_stats();
  afterhours::frame_loop::set_mode(afterhours::frame_loop::Mode::Continuous);
  push({Type::Focused, 800, 600, 2.f});
  check(focused() && afterhours::frame_loop::frame_requested(),
        "focus is pollable and requests a frame in continuous mode");
  check(afterhours::frame_loop::contains(
            afterhours::frame_loop::pending_reasons(),
            afterhours::frame_loop::FrameReason::Window),
        "with the window reason on it");
  afterhours::frame_loop::consume_frame_request();
  push({Type::Focused, 800, 600, 2.f});
  check(pending_count() == 1, "a repeated transition is not a second event");
  push({Type::Unfocused, 800, 600, 2.f});
  check(!focused(), "unfocus clears it");
  push({Type::Deactivated, 800, 600, 2.f});
  check(!app_active(), "the app can be inactive with the window unfocused");
  push({Type::Activated, 800, 600, 2.f});
  check(app_active() && !focused(),
        "and active again without the window taking key status");
  push({Type::Occluded, 800, 600, 2.f});
  push({Type::Exposed, 800, 600, 2.f});
  check(!occluded(), "exposure says the retained frame is showing again");
  evs = take();
  check(evs.size() == 6 && evs[0].type == Type::Focused &&
            evs[5].type == Type::Exposed,
        "every lifecycle event queued in order");
  check(pending_count() == 0, "and taking them empties the queue");
  afterhours::frame_loop::reset_stats();

  clear();
  check(take().empty() && !occluded() && !focused() && app_active() &&
            last_scale() == 0.f,
        "clear resets");

  printf("window_events: %d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
