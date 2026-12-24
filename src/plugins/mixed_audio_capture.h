#pragma once

// A bounded recorder for what the mixer actually produced.
//
// A play log says a game asked for a sound. It cannot say the sound
// reached a buffer, at what level, or in which channel -- which is how a
// silent sokol build passed its own telemetry for months. This is the
// sink a test points at the mix: interleaved frames in, peak and RMS
// out, a WAV when a person wants to hear the evidence.
//
// The recorder itself is backend-free. Sokol feeds it at the end of its
// stream callback, after master volume and clamping, so a muted game
// captures silence rather than passing; raylib feeds it from a mixed
// processor, which is the last buffer raylib shows anyone. If nothing
// drives a mixer, nothing is captured: an empty capture is not silence,
// and the e2e commands refuse to grade one.
//
// Bounded and preallocated at start(), because write() runs on an audio
// thread. Overflow drops whole frames and counts them; stats cover what
// was stored, and dropped_frames says what was not.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <mutex>
#include <vector>

namespace afterhours::mixed_capture {

struct Stats {
  std::size_t frames = 0;
  std::size_t dropped_frames = 0;
  int channels = 0;
  int sample_rate = 0;
  float peak = 0.f;       // loudest sample, either channel
  float peak_left = 0.f;  // channel 0
  float peak_right = 0.f; // channel 1, zero when mono
  double rms = 0.0;       // over every stored sample
  bool active = false;
};

class Recorder {
 public:
  void start(std::size_t capacity_frames, int sample_rate, int channels = 2) {
    std::lock_guard<std::mutex> lock(mutex_);
    channels_ = std::max(1, channels);
    sample_rate_ = sample_rate;
    capacity_frames_ = capacity_frames;
    dropped_ = 0;
    samples_.clear();
    samples_.reserve(capacity_frames_ * static_cast<std::size_t>(channels_));
    active_ = capacity_frames_ > 0;
  }

  void stop() {
    std::lock_guard<std::mutex> lock(mutex_);
    active_ = false;
  }

  [[nodiscard]] bool active() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return active_;
  }

  // Audio-thread side. No allocation: start() reserved the capacity, and
  // anything past it is counted instead of stored. A mono mix into a
  // stereo capture duplicates the channel; extra channels are dropped,
  // because peak_left/peak_right are the questions tests ask.
  void write(const float *interleaved, std::size_t frames, int channels) {
    if (!interleaved || frames == 0 || channels <= 0) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!active_) return;
    const std::size_t stored =
        samples_.size() / static_cast<std::size_t>(channels_);
    const std::size_t room =
        capacity_frames_ > stored ? capacity_frames_ - stored : 0;
    const std::size_t take = std::min(frames, room);
    dropped_ += frames - take;
    for (std::size_t i = 0; i < take; ++i)
      for (int c = 0; c < channels_; ++c)
        samples_.push_back(
            interleaved[i * static_cast<std::size_t>(channels) +
                        static_cast<std::size_t>(std::min(c, channels - 1))]);
  }

  [[nodiscard]] Stats stats() const {
    std::lock_guard<std::mutex> lock(mutex_);
    Stats out;
    out.frames = channels_ > 0
                     ? samples_.size() / static_cast<std::size_t>(channels_)
                     : 0;
    out.dropped_frames = dropped_;
    out.channels = channels_;
    out.sample_rate = sample_rate_;
    out.active = active_;
    double squares = 0.0;
    for (std::size_t i = 0; i < samples_.size(); ++i) {
      const float level = std::abs(samples_[i]);
      out.peak = std::max(out.peak, level);
      if (channels_ > 0 && i % static_cast<std::size_t>(channels_) == 0)
        out.peak_left = std::max(out.peak_left, level);
      if (channels_ > 1 && i % static_cast<std::size_t>(channels_) == 1)
        out.peak_right = std::max(out.peak_right, level);
      squares += static_cast<double>(samples_[i]) * samples_[i];
    }
    out.rms = samples_.empty()
                  ? 0.0
                  : std::sqrt(squares / static_cast<double>(samples_.size()));
    return out;
  }

  [[nodiscard]] std::vector<float> samples() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return samples_;
  }

 private:
  mutable std::mutex mutex_;
  std::vector<float> samples_;
  std::size_t capacity_frames_ = 0;
  std::size_t dropped_ = 0;
  int channels_ = 2;
  int sample_rate_ = 0;
  bool active_ = false;
};

inline Recorder &recorder() {
  static Recorder capture;
  return capture;
}

} // namespace afterhours::mixed_capture
