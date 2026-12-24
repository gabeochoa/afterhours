#pragma once

#include <algorithm>
#include <chrono>
#include <functional>
#include <unordered_map>
#include <utility>

namespace afterhours {

// Bookkeeping, not a device query: direct raylib::PlaySound bypasses it.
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
    e.position = position_of(e);
    e.anchor = clock_();
    e.pitch = std::max(0.01f, pitch);
  }

  void forget(Key key) { entries_.erase(key); }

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
