#pragma once

// Playhead bookkeeping for a backend that will not say where a sound is.
//
// Raylib's Sound has no position query (Music does), so text that syncs to
// a rendered voice line had to trust accumulated dt, and dt drifts from
// the audio clock every time a frame hitches, a pause lands mid-frame, or
// pitch changes. This tracks the calls that move a playhead -- play,
// pause, resume, stop, pitch -- against a monotonic clock, anchored so a
// pitch change bends the slope from where the sound is instead of jumping
// it.
//
// It is bookkeeping, and the header says so rather than dressing it as a
// device query: it knows what our wrappers were asked to do, not when the
// device's buffer actually reached a speaker, and a direct
// raylib::PlaySound call bypasses it entirely. Sokol needs none of this;
// its mixer owns Voice::pos and answers from there.
//
// Backend-free on purpose, with the clock injected, so the arithmetic is
// testable without raylib, a device, or sleeping.

#include <algorithm>
#include <chrono>
#include <functional>
#include <unordered_map>
#include <utility>

namespace afterhours {

class SoundPlayheads {
 public:
  using Key = const void *;
  using Clock = std::function<double()>; // monotonic seconds

  explicit SoundPlayheads(Clock clock = nullptr)
      : clock_(clock ? std::move(clock) : Clock{[] {
          return std::chrono::duration<double>(
                     std::chrono::steady_clock::now().time_since_epoch())
              .count();
        }}) {}

  // A pitch set before play (the usual order: volume, pan, pitch, play)
  // belongs to the play that follows, so play keeps it.
  void play(Key key, double length_seconds) {
    if (!key) return;
    Entry &e = entries_[key];
    e.length = std::max(0.0, length_seconds);
    e.position = 0.0;
    e.anchor = clock_();
    e.playing = e.length > 0.0;
    e.paused = false;
  }

  void pause(Key key) {
    Entry *e = find(key);
    if (!e || !e->playing || e->paused) return;
    e->position = position_of(*e);
    e->paused = true;
    if (e->position >= e->length) e->playing = false;
  }

  void resume(Key key) {
    Entry *e = find(key);
    if (!e || !e->playing || !e->paused) return;
    e->anchor = clock_();
    e->paused = false;
  }

  void stop(Key key) {
    Entry *e = find(key);
    if (!e) return;
    e->position = 0.0;
    e->playing = false;
    e->paused = false;
  }

  void set_pitch(Key key, float pitch) {
    if (!key) return;
    Entry &e = entries_[key];
    // Anchor at the current position first: pitch is a slope, and
    // changing it must not move where the sound already is.
    e.position = position_of(e);
    e.anchor = clock_();
    e.pitch = std::max(0.01f, pitch);
  }

  void forget(Key key) { entries_.erase(key); }

  // Seconds into the sound. A finished sound reads its length (that is
  // where it stopped, and what a reveal sync wants), a stopped one reads
  // zero, and a sound these wrappers never played reads zero.
  [[nodiscard]] double position(Key key) const {
    const auto it = entries_.find(key);
    return it == entries_.end() ? 0.0 : position_of(it->second);
  }

 private:
  struct Entry {
    double length = 0.0;
    double position = 0.0; // at anchor
    double anchor = 0.0;
    float pitch = 1.f;
    bool playing = false;
    bool paused = false;
  };

  Entry *find(Key key) {
    const auto it = entries_.find(key);
    return it == entries_.end() ? nullptr : &it->second;
  }

  [[nodiscard]] double position_of(const Entry &e) const {
    if (!e.playing || e.paused) return std::min(e.position, e.length);
    const double elapsed = std::max(0.0, clock_() - e.anchor);
    return std::min(e.position + elapsed * e.pitch, e.length);
  }

  Clock clock_;
  std::unordered_map<Key, Entry> entries_;
};

} // namespace afterhours
