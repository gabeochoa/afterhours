#pragma once

// A live window resize: AppKit's tracking loop, not a programmatic
// setFrame:.
//
// `resize` and `resize_steps` are one set_window_size per step. No
// tracking loop, no WillStart/DidEnd, no display link ticking underneath
// -- which means a script can't reach the path a person's drag actually
// takes, and deferrals or per-width measuring gated on it were gated on a
// path nobody drags (afterhours_gaps.md #594).
//
// The macOS backend posts real NSEvents instead: a left-down in the theme
// frame's resize zone, then paced mouse-dragged events, then the up,
// through -[NSApplication postEvent:atStart:]. AppKit can't tell those
// from the window server's, so the same theme frame runs the same loop.
// Pacing matters more than it looks. Posting the whole drag at once still
// gets a windowDidResize per step, but the loop drains them back to back
// and paints nothing in between, so a gate built on that would report
// every size skipped and tell you nothing about your app.
//
// What this doesn't exercise is the window server's side -- presentation
// timing against a real cursor -- and postEvent: from a second thread
// contends with the main thread's queue lock, so drags arrive in bursts
// and the applied-step cadence is a mix of AppKit's and the driver's. The
// settled size can also sit a few points from the target, because the
// loop sizes from the last drag it processed and a mouse-up moves nothing.
//
// This header is the record and the arithmetic, which run anywhere. The
// driver lives in the Objective-C++ TU (window_macos.h) behind the
// extern "C" seam below, and everywhere else the command refuses by name
// rather than quietly doing setFrame: and calling it a live resize.

#include <cstdint>
#include <string>
#include <vector>

namespace afterhours::testing::live_resize {

// One size AppKit applied, and how many live-resize draws the backend had
// made once that notification finished. The resize draw runs inside the
// windowDidResize swizzle, so a size that got its frame is already counted
// here -- which makes a step that didn't move the count the whole signal.
struct Step {
  int width = 0;
  int height = 0;
  int draws = 0;
};

struct Record {
  bool started = false;   // WillStartLiveResize fired
  bool ended = false;     // DidEndLiveResize fired
  bool posting = false;   // the driver is still posting drags
  int draws_at_start = 0;
  int draws_at_end = 0;
  int start_width = 0, start_height = 0;
  int end_width = 0, end_height = 0;
  std::vector<Step> steps;

  // Applied sizes that never got a frame. Hanabi's gate fails on this
  // with the sync draw switched off, which is the planted control that
  // says the number means something -- and it's not hypothetical here:
  // the first run of this command applied 23 sizes and drew none,
  // because the resize draw sat behind a macro the build didn't define.
  [[nodiscard]] int sizes_skipped() const {
    int skipped = 0;
    int previous = draws_at_start;
    for (const Step &s : steps) {
      if (s.draws <= previous)
        ++skipped;
      previous = s.draws;
    }
    return skipped;
  }
  [[nodiscard]] int draws() const { return draws_at_end - draws_at_start; }

  [[nodiscard]] std::string summary() const {
    return "live resize " + std::to_string(start_width) + "x" +
           std::to_string(start_height) + " -> " + std::to_string(end_width) +
           "x" + std::to_string(end_height) + ": " +
           std::to_string(steps.size()) + " steps, " +
           std::to_string(draws()) + " live draws, " +
           std::to_string(sizes_skipped()) + " sizes skipped";
  }
};

// The last drag this process ran. One at a time: a second drag while the
// first tracks would fight it for the same window.
inline Record &last() {
  static Record r;
  return r;
}
inline bool &has_record() {
  static bool b = false;
  return b;
}
inline void reset() {
  last() = {};
  has_record() = false;
}

} // namespace afterhours::testing::live_resize

#if defined(SOKOL_METAL) && defined(__APPLE__)
// Implemented in window_macos.h, which is the Objective-C++ TU. Plain C
// across the seam, like the rest of that file, so no AppKit type reaches
// a header every e2e consumer includes.
//
// start: 0 refused (no live window, not resizable, a drag already
// running), 1 the drag is posting. poll fills the counters and returns 1
// once DidEndLiveResize has fired. step(i) reads one applied size.
extern "C" int metal_live_resize_drag_start(int dw, int dh, int steps,
                                            int interval_ms);
extern "C" int metal_live_resize_drag_poll(int *started, int *posting,
                                           int *steps, int *draws_at_start,
                                           int *draws_at_end,
                                           int *start_w, int *start_h,
                                           int *end_w, int *end_h);
extern "C" int metal_live_resize_drag_step(int index, int *w, int *h,
                                           int *draws);
extern "C" int metal_live_resize_draw_count(void);
#endif

namespace afterhours::testing::live_resize {

// Why this build can't drag, or empty when it can try. A refusal a script
// can read beats a command that passes having done something else.
inline std::string unavailable_reason(bool headless) {
#if defined(SOKOL_METAL) && defined(__APPLE__)
  return headless ? "this run is headless, so there's no window to drag"
                  : "";
#else
  (void)headless;
  return "a live resize needs AppKit's tracking loop (macOS sokol); this "
         "backend has no equivalent, and resize_steps is the programmatic "
         "path";
#endif
}

inline bool start(int dw, int dh, int steps, int interval_ms) {
#if defined(SOKOL_METAL) && defined(__APPLE__)
  reset();
  return metal_live_resize_drag_start(dw, dh, steps, interval_ms) != 0;
#else
  (void)dw; (void)dh; (void)steps; (void)interval_ms;
  return false;
#endif
}

// Pull the driver's record across. True once the drag has ended.
inline bool poll() {
#if defined(SOKOL_METAL) && defined(__APPLE__)
  Record &r = last();
  int started = 0, posting = 0, n = 0;
  const int ended = metal_live_resize_drag_poll(
      &started, &posting, &n, &r.draws_at_start, &r.draws_at_end,
      &r.start_width, &r.start_height, &r.end_width, &r.end_height);
  r.started = started != 0;
  r.posting = posting != 0;
  r.ended = ended != 0;
  r.steps.clear();
  for (int i = 0; i < n; ++i) {
    Step s;
    if (metal_live_resize_drag_step(i, &s.width, &s.height, &s.draws))
      r.steps.push_back(s);
  }
  has_record() = true;
  return r.ended;
#else
  return false;
#endif
}

} // namespace afterhours::testing::live_resize
