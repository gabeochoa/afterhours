#pragma once

// An ordered set-piece the caller draws: boot modules, a cutscene's beats, a
// loading screen whose list stays visible. IntroSequence fades one step in and
// out and alpha() sits at 1 for the whole hold, so there's nothing to drive
// hands, camera roll or audio with. This type owns time and completion only.
// Steps carry no draw callback, no sprite and no text.
//
// Overshoot is the one policy a game will notice, because screenshot tests get
// tuned against it. Carry, the default, feeds the leftover of an update into
// the next step, so total time doesn't depend on frame rate. Discard throws
// that leftover away, so an update completes at most one step that consumed
// time and the sequence runs longer at low frame rates (toss's boot discards,
// and carrying would shorten it by about 0.1s). A step that was already
// complete on entry — zero duration, or a done predicate that turned true
// between frames — chains without eating the update under either policy,
// because it didn't consume any of it.

#include <algorithm>
#include <cstddef>
#include <functional>
#include <initializer_list>
#include <optional>
#include <utility>
#include <vector>

namespace afterhours::sequence {

enum class Overshoot {
  Carry,   // leftover dt continues into the next step
  Discard, // leftover dt past a timed boundary is thrown away
};

template <typename Id> struct Sequence {
  struct Step {
    Id id;
    // Minimum time on this step. Zero means the step is as long as its
    // predicate takes, or instant when there isn't one.
    float duration = 0.f;
    // Optional done predicate (loading finished, the ball settled). The step
    // completes only once duration has elapsed and this returns true, so
    // duration 0 plus a predicate is a pure wait and duration 1.2 plus a
    // predicate shows a card for at least 1.2s. It's sampled when the
    // duration elapses and again at the start of each later update, never
    // continuously inside one.
    std::function<bool()> done_when = nullptr;
    std::function<void()> on_start = nullptr;
    std::function<void()> on_complete = nullptr;
  };

  Sequence() = default;
  explicit Sequence(Overshoot policy) : policy_(policy) {}
  Sequence(std::initializer_list<Step> steps,
           Overshoot policy = Overshoot::Carry)
      : steps_(steps), policy_(policy) {}
  Sequence(std::vector<Step> steps, Overshoot policy = Overshoot::Carry)
      : steps_(std::move(steps)), policy_(policy) {}

  void add(Step step) {
    // Appending to a finished sequence revives it at the new step; the
    // finished callback can then fire again for the longer sequence.
    if (finished()) finished_fired_ = false;
    steps_.push_back(std::move(step));
  }
  void set_overshoot(Overshoot policy) { policy_ = policy; }
  Overshoot overshoot() const { return policy_; }
  // Sequence-wide completion callback, after the step's own on_complete.
  void on_complete(std::function<void(Id)> fn) {
    on_complete_fn_ = std::move(fn);
  }
  void on_finished(std::function<void()> fn) {
    on_finished_fn_ = std::move(fn);
  }

  std::optional<Id> current() const {
    return index_ < steps_.size()
               ? std::optional<Id>{steps_[index_].id}
               : std::nullopt;
  }
  size_t index() const { return index_; }
  size_t size() const { return steps_.size(); }
  bool finished() const { return index_ >= steps_.size(); }
  const std::vector<Step> &steps() const { return steps_; }

  // Ids should be unique. A repeat answers for its first step, and an id the
  // sequence doesn't have is simply never complete.
  bool is_complete(const Id &id) const {
    const size_t at = find(id);
    return at < index_;
  }
  bool is_current(const Id &id) const { return find(id) == index_ && !finished(); }

  // 0..1 within the current step. A step held by its predicate past its
  // duration reads 1, and a zero-duration wait reads 0, because neither has
  // timed progress left to report.
  float progress() const { return progress_at(index_); }
  float progress(const Id &id) const { return progress_at(find(id)); }

  float step_elapsed() const { return finished() ? 0.f : step_time_; }
  // Sequence time, not wall time: actual time completed steps took (a
  // predicate hold counts) plus the current step. Discarded overshoot and dt
  // fed after the finish don't count, so this can pass total() only while a
  // predicate holds a step past its duration.
  float elapsed() const {
    return completed_time_ + (finished() ? 0.f : step_time_);
  }
  // Nominal length, the sum of durations. Predicate holds aren't in it.
  float total() const {
    float sum = 0.f;
    for (const Step &s : steps_) sum += std::max(0.f, s.duration);
    return sum;
  }
  float overall_progress() const {
    if (finished()) return 1.f;
    const float t = total();
    return t > 0.f ? std::clamp(elapsed() / t, 0.f, 1.f) : 0.f;
  }

  void update(float dt) {
    if (dt < 0.f) dt = 0.f;
    if (finished()) { fire_finished(); return; }
    start_if_needed();
    while (!finished()) {
      const Step &s = steps_[index_];
      const float duration = std::max(0.f, s.duration);
      if (step_time_ >= duration) {
        // Already complete on entry, or waiting on the predicate.
        if (!s.done_when || s.done_when()) { complete_current(); continue; }
        step_time_ += dt; // the whole update is predicate hold
        return;
      }
      if (dt <= 0.f) return;
      const float need = duration - step_time_;
      if (dt < need) { step_time_ += dt; return; }
      step_time_ = duration;
      dt -= need;
      if (s.done_when && !s.done_when()) {
        step_time_ += dt; // duration elapsed, work hasn't; rest is hold
        return;
      }
      complete_current();
      if (policy_ == Overshoot::Discard) return; // leftover is the point
    }
  }

  // Back to the first step as if newly built. Callbacks stay registered and
  // on_start fires again on the next update, which is what reset_to_boot
  // wants; nothing fires here, so reset is safe inside a callback.
  void reset() {
    index_ = 0;
    step_time_ = 0.f;
    completed_time_ = 0.f;
    started_ = false;
    finished_fired_ = false;
  }

private:
  size_t find(const Id &id) const {
    for (size_t i = 0; i < steps_.size(); ++i)
      if (steps_[i].id == id) return i;
    return steps_.size();
  }
  float progress_at(size_t at) const {
    if (at < index_) return 1.f;
    if (at != index_ || finished()) return 0.f;
    const float duration = steps_[at].duration;
    return duration > 0.f ? std::clamp(step_time_ / duration, 0.f, 1.f) : 0.f;
  }
  void start_if_needed() {
    if (started_ || finished()) return;
    started_ = true;
    if (steps_[index_].on_start) steps_[index_].on_start();
  }
  void complete_current() {
    const Id id = steps_[index_].id;
    completed_time_ += step_time_;
    step_time_ = 0.f;
    ++index_;
    // Copy before calling: a callback may add() and reallocate steps_.
    if (auto fn = steps_[index_ - 1].on_complete) fn();
    if (on_complete_fn_) on_complete_fn_(id);
    if (finished()) { fire_finished(); return; }
    started_ = false;
    start_if_needed();
  }
  void fire_finished() {
    if (finished_fired_) return;
    finished_fired_ = true;
    if (on_finished_fn_) on_finished_fn_();
  }

  std::vector<Step> steps_;
  Overshoot policy_ = Overshoot::Carry;
  std::function<void(Id)> on_complete_fn_;
  std::function<void()> on_finished_fn_;
  size_t index_ = 0;
  float step_time_ = 0.f;
  float completed_time_ = 0.f;
  bool started_ = false;
  bool finished_fired_ = false;
};

} // namespace afterhours::sequence
