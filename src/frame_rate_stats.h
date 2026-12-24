#pragma once

#include <algorithm>
#include <cmath>

#include "logging.h"

namespace afterhours {

struct FrameRateStats {
  explicit FrameRateStats(float window_seconds = 1.f)
      : window(window_seconds) {
    if (window <= 0.f) {
      log_error("FrameRateStats: window must be positive, got {}", window);
      window = 1.f;
    }
  }

  bool add(float dt) {
    // A first windowed frame reports dt 0 (nothing to diff against yet).
    // Counting it would add a frame that took no time and inflate fps.
    if (dt == 0.f)
      return false;
    if (dt < 0.f || !std::isfinite(dt)) {
      log_warn("FrameRateStats: invalid dt {} ignored", dt);
      return false;
    }
    elapsed += static_cast<double>(dt);
    frames++;
    longest = std::max(longest, dt);
    if (elapsed < static_cast<double>(window))
      return false;
    last_fps = static_cast<float>(frames / elapsed);
    last_avg_ms = static_cast<float>(elapsed * 1000.0 / frames);
    last_max_ms = longest * 1000.f;
    elapsed = 0.0;
    frames = 0;
    longest = 0.f;
    has_window = true;
    return true;
  }

  [[nodiscard]] bool ready() const { return has_window; }
  // The last complete window when there is one. Before the first window
  // closes this is the partial window so far, which is what a caller in
  // the first second wants; ready() still says whether a full window has
  // closed, and nobody has to guess whether 0 means slow or just started.
  [[nodiscard]] float fps() const {
    if (has_window)
      return last_fps;
    return elapsed > 0.0 ? static_cast<float>(frames / elapsed) : 0.f;
  }
  [[nodiscard]] bool has_frames() const { return has_window || frames > 0; }
  void reset() {
    elapsed = 0.0;
    frames = 0;
    longest = 0.f;
    has_window = false;
    last_fps = 0.f;
    last_avg_ms = 0.f;
    last_max_ms = 0.f;
  }
  [[nodiscard]] float avg_frame_ms() const { return last_avg_ms; }
  [[nodiscard]] float max_frame_ms() const { return last_max_ms; }

private:
  float window;
  double elapsed = 0.0;
  int frames = 0;
  float longest = 0.f;
  bool has_window = false;
  float last_fps = 0.f;
  float last_avg_ms = 0.f;
  float last_max_ms = 0.f;
};

} // namespace afterhours
