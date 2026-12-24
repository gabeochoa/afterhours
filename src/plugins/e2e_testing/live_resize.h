#pragma once

// Real AppKit tracking loop via paced NSEvents, not setFrame:.
// Unpaced drags paint nothing between sizes. Not window-server
// presentation; bursts possible, settled size may miss target slightly.
// Record/arithmetic here; macOS driver behind extern C, else refusal.

#include <format>
#include <string>
#include <vector>

namespace afterhours::testing::live_resize {

// Draws after notification: unmoved count = skipped size.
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
    return std::format("live resize {}x{} -> {}x{}: {} steps, {} live "
                       "draws, {} sizes skipped",
                       start_width, start_height, end_width, end_height,
                       steps.size(), draws(), sizes_skipped());
  }
};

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
// window_macos.h; plain C seam. start 0=refused; poll 1=ended.
extern "C" int metal_live_resize_drag_start(int dw, int dh, int steps,
                                            int interval_ms);
extern "C" int metal_live_resize_drag_poll(int *started, int *posting,
                                           int *steps, int *draws_at_start,
                                           int *draws_at_end,
                                           int *start_w, int *start_h,
                                           int *end_w, int *end_h);
extern "C" int metal_live_resize_drag_step(int index, int *w, int *h,
                                           int *draws);
#endif

namespace afterhours::testing::live_resize {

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
