// Mixed frame admission: immediate, periodic and continuous demands over one
// base, driven with synthetic callback time so the counts are exact.

#include <afterhours/src/frame_loop.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
static bool near(double a, double b) { return std::fabs(a - b) < 1e-9; }

int main() {
  using namespace afterhours::frame_loop;
  printf("Running mixed_frame_admission tests...\n\n");

  // A capped continuous host is woken early, once.
  {
    CadenceDriver driver(Mode::Continuous, 10);
    driver.prime();
    check(driver.on_callback(0.0).admission == Admission::Base,
          "the base admits the primed callback");
    check(!driver.on_callback(0.01).admitted, "the cap holds 10ms in");
    AdmissionInput input;
    input.add_immediate(FrameReason::Input | FrameReason::Async);
    const auto early = driver.on_callback(0.01, input);
    check(early.admitted && early.admission == Admission::Immediate &&
              contains(early.reasons, FrameReason::Input) &&
              contains(early.reasons, FrameReason::Async),
          "a request draws 80ms before the cap, with both reasons on it");
    check(near(early.dt, 0.02), "dt is the time since the frame that ran");
    check(!driver.on_callback(0.01).admitted,
          "the regular clock restarted, so no second frame follows it");
    check(driver.on_callback(0.09).admitted,
          "and the base comes due a whole period after it");
  }

  // The cap is a ceiling on regular frames, in both modes.
  {
    CadenceDriver driver(Mode::OnDemand, 60);
    AdmissionInput moving;
    moving.add_continuous(FrameReason::Animation);
    int frames = 0;
    for (int i = 0; i < 120; i++)
      frames += driver.on_callback(1.0 / 120.0, moving).admitted ? 1 : 0;
    check(frames == 60, "continuous motion on a 120Hz panel runs at the cap");

    CadenceDriver fast(Mode::OnDemand, 60);
    AdmissionInput periodic;
    periodic.add_periodic(0.001, FrameReason::Timer);
    check(!fast.on_callback(0.008, periodic).admitted &&
              fast.on_callback(0.009, periodic).admitted,
          "a periodic demand faster than the cap gets the cap");

    CadenceDriver slow(Mode::OnDemand, 60);
    AdmissionInput pulse;
    pulse.add_periodic(0.5, FrameReason::Timer);
    check(!slow.on_callback(0.499, pulse).admitted,
          "a periodic demand slower than the cap keeps its interval");
    const auto due = slow.on_callback(0.001, pulse);
    check(due.admitted && due.admission == Admission::Periodic &&
              contains(due.reasons, FrameReason::Timer),
          "and says a timer admitted it");
  }

  // All three at once, which is the app the bool could not express: a 2 fps
  // idle pulse, motion at 60 for a stretch in the middle, and a worker
  // finishing in a quiet part.
  {
    CadenceDriver driver(Mode::OnDemand, 60);
    std::vector<double> dts;
    std::vector<AdmissionInput> inputs;
    for (int i = 0; i < 600; i++) { // ten seconds at 60 callbacks a second
      dts.push_back(1.0 / 60.0);
      AdmissionInput input;
      input.add_periodic(0.5, FrameReason::Timer);
      if (i >= 240 && i < 300) // one second of motion
        input.add_continuous(FrameReason::Animation);
      if (i == 100)
        input.add_immediate(FrameReason::Async);
      inputs.push_back(input);
    }
    int immediate = 0, continuous = 0, periodic = 0;
    const auto stats = drive_headless_admission(
        driver, dts, inputs, [&](const CadenceDecision &d) {
          immediate += d.admission == Admission::Immediate;
          continuous += d.admission == Admission::Continuous;
          periodic += d.admission == Admission::Periodic;
        });
    printf("  ten seconds: %llu callbacks, %llu frames (%d periodic, %d "
           "continuous, %d immediate)\n",
           (unsigned long long)stats.callbacks,
           (unsigned long long)stats.admitted, periodic, continuous,
           immediate);
    check(immediate == 1, "the worker completion drew exactly one frame");
    check(continuous == 60, "the second of motion ran at the display rate");
    // 18 pulses would be ten seconds at 2 fps with nothing else in it; the
    // motion and the completion each restart the clock, so fewer are due.
    check(periodic > 0 && periodic < 20,
          "the rest is the idle pulse, not the display rate");
    check(stats.admitted ==
              static_cast<uint64_t>(immediate + continuous + periodic),
          "every admitted frame says what admitted it");
  }

  // Nothing scheduled is a different answer from something scheduled soon:
  // it is what lets a display link pause with no timer booked.
  {
    CadenceDriver driver(Mode::OnDemand, 60);
    check(!driver.seconds_until_next_frame({}).has_value(),
          "an idle on-demand host has no next frame");
    AdmissionInput periodic;
    periodic.add_periodic(0.5, FrameReason::Timer);
    driver.on_callback(0.2, periodic);
    check(driver.seconds_until_next_frame(periodic) &&
              near(*driver.seconds_until_next_frame(periodic), 0.3),
          "a periodic demand says how long the host may sleep");
    AdmissionInput requested;
    requested.add_immediate(FrameReason::Input);
    check(driver.seconds_until_next_frame(requested) == 0.0,
          "a request is due now");
    CadenceDriver base(Mode::Continuous, 0);
    check(base.seconds_until_next_frame({}) == 0.0,
          "an uncapped continuous host is always due");
  }

  // Absolute stamps anchor rather than credit the process's startup time.
  {
    CadenceDriver driver(Mode::OnDemand, 60);
    AdmissionInput periodic;
    periodic.add_periodic(0.5, FrameReason::Timer);
    check(!driver.on_callback_at(5000.0, periodic).admitted,
          "the first stamp credits no elapsed time");
    check(driver.on_callback_at(5000.5, periodic).admitted,
          "and the interval runs from it");
    check(near(driver.now(), 5000.5), "the driver knows what time it is");
  }

  // The global scheduler: keyed demands, coalesced reasons, worker wakes.
  {
    clear_cadence_demands();
    reset_stats();
    set_mode(Mode::OnDemand);
    std::atomic<int> wakes = 0;
    set_wake_handler([&] { wakes++; });

    check(request_periodic("timers", 0.1), "a periodic demand is taken");
    check(request_periodic("pulse", 0.5), "and another beside it");
    check(request_continuous("backdrop"), "and a continuous one");
    auto input = admission_input();
    check(input.continuous && near(input.periodic_interval, 0.1),
          "the shortest periodic interval and the motion both register");
    check(request_periodic("timers", 0.25),
          "a key replaces its own demand");
    check(near(admission_input().periodic_interval, 0.25),
          "without leaving the old interval behind");
    check(clear_cadence_demand("backdrop") &&
              !admission_input().continuous,
          "withdrawing motion leaves the timers");
    check(!clear_cadence_demand("backdrop"),
          "withdrawing it twice is not a change");

    check(!request_periodic("bad", 0.0) && !request_periodic("", 0.1) &&
              !set_cadence_demand("now", {CadenceClass::Immediate, 0.0,
                                          FrameReason::Input}),
          "a standing 'now', a zero interval and no key are all refused");
    check(cadence_demands().size() == 2, "and none of them was stored");

    request_frame(FrameReason::Input);
    request_frame(FrameReason::Window);
    check(contains(pending_reasons(), FrameReason::Input) &&
              contains(pending_reasons(), FrameReason::Window),
          "coalesced requests keep every reason");
    input = take_admission_input();
    check(any(input.immediate_reasons) && !frame_requested(),
          "taking the input consumes the requests and keeps the demands");
    check(admission_input().periodic_interval > 0.0,
          "which are still standing afterwards");
    check(wakes > 0, "the platform was told a callback is needed");

    const uint64_t seen = generation();
    std::thread worker([] {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      request_frame(FrameReason::Async);
    });
    const auto start = std::chrono::steady_clock::now();
    check(wait_for_change(5000, seen),
          "a worker completion wakes a host sleeping on an old schedule");
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - start)
                        .count();
    worker.join();
    check(ms < 1000, "promptly, not at the timeout");
    check(contains(consume_frame_reasons(), FrameReason::Async),
          "and the frame it asked for says why");

    const uint64_t quiet = generation();
    check(!wait_for_change(20, quiet),
          "a schedule nobody changes sleeps through");

    note_decision({true, 0.5, Admission::Periodic, FrameReason::Timer});
    note_decision({});
    check(last_frame_decision().admission == Admission::Periodic &&
              near(last_frame_decision().dt, 0.5),
          "a skipped callback does not overwrite the last frame");
    check(stats().frames_run == 1 && stats().frames_skipped == 1,
          "both callbacks are counted");

    set_wake_handler(nullptr);
    clear_cadence_demands();
    reset_stats();
    set_mode(Mode::Continuous);
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
