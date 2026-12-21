// Deadlines and frame declarations: a caret, a tween and a system that knows
// when it expires, against synthetic callback time where the counts are exact.

#define AFTER_HOURS_USE_NONE 1
#define FMT_HEADER_ONLY
#include <afterhours/src/plugins/animation.h>
#include <afterhours/src/plugins/ui/text_input/utils.h>

#include <cmath>
#include <cstdio>
#include <string>

using namespace afterhours;
namespace fl = frame_loop;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
static bool near(double a, double b, double eps = 1e-6) {
  return std::fabs(a - b) < eps;
}
static void reset() {
  fl::clear_frame_declarations();
  fl::clear_cadence_demands();
  fl::reset_stats();
  fl::end_admitted_frame();
}

struct Toast : System<> {
  double expires = 0.0;
  bool should_iterate() const override { return false; }
  std::optional<double> next_frame_at() const override {
    return expires > 0.0 ? std::optional<double>(expires) : std::nullopt;
  }
};

int main() {
  printf("Running frame_deadlines tests...\n\n");
  reset();

  // A deadline lands at its time, past the cap and before a periodic demand.
  {
    fl::CadenceDriver driver(fl::Mode::OnDemand, 10);
    fl::AdmissionInput input;
    input.add_periodic(0.5, fl::FrameReason::Timer);
    input.add_deadline(0.53, fl::FrameReason::Timer);
    input.add_deadline(0.21, fl::FrameReason::State);
    input.add_deadline(0.21, fl::FrameReason::Timer);
    check(input.next_deadline && near(*input.next_deadline, 0.21) &&
              fl::contains(input.deadline_reasons, fl::FrameReason::State) &&
              fl::contains(input.deadline_reasons, fl::FrameReason::Timer),
          "the earliest deadline wins and keeps the reasons that share it");
    check(driver.seconds_until_next_frame(input) &&
              near(*driver.seconds_until_next_frame(input), 0.21),
          "the host sleeps to the deadline, not the periodic interval");
    check(!driver.on_callback(0.20, input).admitted, "not before it");
    const auto due = driver.on_callback(0.01, input);
    check(due.admitted && due.admission == fl::Admission::Deadline,
          "and draws at it, though the cap and the pulse are both later");
  }

  // Ten seconds of caret, the measured case. A 100ms periodic cadence is a
  // hundred frames; the blink itself changes nineteen times.
  {
    reset();
    fl::CadenceDriver driver(fl::Mode::OnDemand, 60);
    fl::declare_next_frame_at("ui.caret", 0.53);
    int frames = 0;
    for (int i = 0; i < 600; i++) {
      const auto decision =
          driver.on_callback(1.0 / 60.0, fl::take_admission_input());
      if (!decision.admitted)
        continue;
      frames++;
      fl::begin_admitted_frame();
      fl::declare_next_frame_at("ui.caret", driver.now() + 0.53);
      fl::end_admitted_frame();
    }
    printf("  ten seconds of caret: %d frames\n", frames);
    check(frames >= 18 && frames <= 20,
          "a caret draws when it blinks, not ten times a second");
    reset();
  }

  // Declarations last one frame. A spinner that stopped being built has
  // nothing to withdraw.
  {
    fl::begin_admitted_frame();
    fl::declare_continuous("spinner");
    fl::declare_next_frame_at("toast", 5.0);
    fl::end_admitted_frame();
    check(fl::admission_input().continuous &&
              fl::admission_input().next_deadline,
          "a frame's declarations schedule the next one");
    fl::begin_admitted_frame();
    fl::end_admitted_frame();
    check(!fl::admission_input().continuous &&
              !fl::admission_input().next_deadline,
          "and a frame that declares nothing leaves the host idle");
    check(!fl::declare_next_frame_at("", 1.0) &&
              !fl::declare_next_frame_in("x", -1.0) &&
              !fl::declare_continuous(""),
          "no key and a negative delay are refused");
    reset();
  }

  // A system returning next_frame_at, collected by the manager.
  {
    SystemManager manager;
    auto toast = std::make_unique<Toast>();
    toast->expires = fl::now_seconds() + 0.3;
    const double expires = toast->expires;
    manager.register_update_system(std::move(toast));
    Entities entities;
    manager.tick(entities, 0.016f);
    const auto deadlines = fl::frame_deadlines();
    check(deadlines.size() == 1 &&
              near(deadlines.begin()->second.first, expires),
          "the manager merges a system's deadline");
    reset();
  }

  // The caret itself.
  {
    text_input::HasTextInputState state;
    const double before = fl::now_seconds();
    check(text_input::update_blink(state, 0.01f), "the caret starts visible");
    auto deadlines = fl::frame_deadlines();
    check(deadlines.count("ui.caret") == 1 &&
              deadlines["ui.caret"].first - before > 0.50 &&
              deadlines["ui.caret"].first - before < 0.54,
          "and publishes the half-cycle it has left");
    state.cursor_blink_timer = 0.52f;
    text_input::reset_blink(state);
    deadlines = fl::frame_deadlines();
    check(deadlines.size() == 1 &&
              deadlines["ui.caret"].first - fl::now_seconds() > 0.50,
          "typing replaces the deadline rather than drawing an early frame");
    reset();
  }

  // Motion tracks: continuous while moving, a deadline while delayed, and
  // nothing once landed.
  {
    Entity entity;
    motion::HasTracks tracks;
    tracks.track<float>(1).from(0.f).to(100.f, motion::Spring{});
    check(fl::frame_requested(),
          "a track started mid-frame asks for one frame at once");
    fl::reset_stats();
    motion::AdvanceTracks system;
    system.once(0.016f);
    system.for_each_with(entity, tracks, 0.016f);
    check(system.wants_continuous_frames() && !system.next_frame_at(),
          "a moving track declares continuous frames");
    check(system.frame_reason() == fl::FrameReason::Animation,
          "for animation, not for a timer");
    system.once(5.f);
    system.for_each_with(entity, tracks, 5.f);
    check(!system.wants_continuous_frames() && !system.next_frame_at(),
          "and its terminal frame declares nothing");

    motion::HasTracks delayed;
    delayed.track<float>(2).from(0.f).to(1.f, motion::Spring{}).delay(0.5f);
    fl::reset_stats();
    system.once(0.016f);
    system.for_each_with(entity, delayed, 0.016f);
    const auto at = system.next_frame_at();
    check(!system.wants_continuous_frames() && at &&
              *at - fl::now_seconds() > 0.45 &&
              *at - fl::now_seconds() < 0.52,
          "a delayed track is one deadline, not half a second of frames");
    motion::pause(true);
    check(!system.next_frame_at(), "a paused clock declares nothing");
    motion::pause(false);
    reset();
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
