#pragma once

// A typed envelope over jobs::Pool, for work that can fail and deserves
// another try: a battle request, an upload, a fetch behind a loading
// spinner.
//
//   jobs::typed::Pool typed(2, 16);
//   auto handle = typed.submit(
//       "battle request",
//       [](std::stop_token stop) -> jobs::typed::Result<Battle, HttpError> {
//         ...return battle;  or  return jobs::typed::unexpected(error);
//       },
//       [](jobs::typed::Result<Battle, jobs::typed::Failure<HttpError>> r) {
//         if (r) start_battle(*r); else show(r.error());
//       },
//       {.max_attempts = 4, .first_backoff = std::chrono::milliseconds(250)});
//   // each frame, on the thread that made the pool:
//   typed.pump(now);
//   typed.drain(now);
//
// The delivery callback runs once, on that thread, when the job has
// succeeded or has run out of attempts. Failures in between are the
// envelope's problem, which is the point: a game used to retry a failed
// battle request every frame because nothing anywhere knew the request had
// reached a terminal state.
//
// jobs::Pool stays the right tool for fire-and-forget work. This header
// only uses its public API, and it owns the pool so that a refused
// submission can honestly say whether the queue was full or the pool is
// gone. Nothing here dedupes by key or fences a replaced job; that is a
// different question from whether this job's session is still alive.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include "jobs.h"

#if __has_include(<expected>)
#include <expected>
#if defined(__cpp_lib_expected)
namespace typed_jobs_std = std;
#else
#include "../../expected.hpp"
namespace typed_jobs_std = tl;
#endif
#else
#include "../../expected.hpp"
namespace typed_jobs_std = tl;
#endif

namespace afterhours::jobs::typed {

using Time = std::chrono::steady_clock::time_point;

template <class T, class E> using Result = typed_jobs_std::expected<T, E>;

template <class E> [[nodiscard]] auto unexpected(E &&error) {
  return typed_jobs_std::unexpected(std::decay_t<E>(std::forward<E>(error)));
}

// Every state the envelope can actually see. AwaitingDelivery earns its
// place because the work returning and the owner thread draining are
// different moments, sometimes frames apart, and a spinner that calls both
// of them "running" is guessing.
enum class State {
  Queued,             // the pool has it, no worker has entered the work
  Running,            // a worker is inside the work function
  AwaitingDelivery,   // the attempt finished; drain() has not seen it yet
  WaitingToRetry,     // an attempt failed, pump() resubmits it when due
  Succeeded,          // delivered, once
  Failed,             // out of attempts, delivered once with the last error
  Cancelled,          // cancelled, or shut down; nothing will be delivered
  DroppedStaleSession // its session ended, so the result was dropped
};

[[nodiscard]] inline const char *state_name(State state) {
  switch (state) {
  case State::Queued: return "queued";
  case State::Running: return "running";
  case State::AwaitingDelivery: return "awaiting delivery";
  case State::WaitingToRetry: return "waiting to retry";
  case State::Succeeded: return "succeeded";
  case State::Failed: return "failed";
  case State::Cancelled: return "cancelled";
  case State::DroppedStaleSession: return "dropped stale session";
  }
  return "unknown";
}

[[nodiscard]] inline bool is_terminal(State state) {
  return state == State::Succeeded || state == State::Failed ||
         state == State::Cancelled || state == State::DroppedStaleSession;
}

struct RetryPolicy {
  int max_attempts = 1; // the first try counts, so 1 means no retries
  std::chrono::milliseconds first_backoff{250};
  double backoff_multiplier = 2.0;
  std::chrono::milliseconds max_backoff{30'000};

  // The work's own errors are always retryable up to the bound. A throw is
  // not, by default, because a throw reaching here usually means the code
  // is wrong rather than the network, and retrying a bug four times only
  // delays the log line. Turn this on when the thing being called throws
  // for ordinary transient reasons.
  bool retry_thrown = false;
};

// How long to wait after attempt `failed_attempt` (1-based) failed. A pure
// function of the policy, so a test can state the exact times and a game can
// show the player how long the reconnect will take.
[[nodiscard]] inline std::chrono::milliseconds
backoff_after(const RetryPolicy &policy, int failed_attempt) {
  const double cap =
      static_cast<double>(std::max<int64_t>(0, policy.max_backoff.count()));
  double ms =
      static_cast<double>(std::max<int64_t>(0, policy.first_backoff.count()));
  const double multiplier =
      policy.backoff_multiplier >= 1.0 ? policy.backoff_multiplier : 1.0;
  for (int i = 1; i < failed_attempt; i++) ms *= multiplier;
  return std::chrono::milliseconds(
      static_cast<int64_t>(std::llround(std::min(ms, cap))));
}

// What a terminal failure carries. `error` is the work's own error from its
// last attempt, untouched. The envelope cannot invent an E for a work
// function that threw, so that case leaves `error` empty and puts the
// exception's words in `thrown`.
template <class E> struct Failure {
  std::optional<E> error;
  std::string thrown;
  int attempts = 0;

  [[nodiscard]] bool threw() const { return !error.has_value(); }
};

// A submission the envelope would not take. The pool's bounded queue is
// backpressure a caller asked for, so a full queue refuses the job by name
// rather than parking it in a second, unbounded queue behind the first one.
struct Refusal {
  enum class Kind { QueueFull, ShutDown };
  Kind kind;
  std::string name;
};

struct DrainResult {
  size_t delivered = 0;        // callbacks that ran
  size_t retries_scheduled = 0;
  size_t dropped_stale = 0;
};

struct PumpResult {
  size_t resubmitted = 0;
  size_t queue_full = 0; // due retries the pool had no room for; still waiting
};

namespace detail {

template <class> struct result_traits;
template <class T, class E> struct result_traits<Result<T, E>> {
  using value = T;
  using error = E;
};

// One job, from submission to its terminal state. The envelope owns the
// retry state here rather than in the pool, because the pool never sees a
// job between attempts: a waiting retry holds no queue slot and no worker.
// The handle a caller keeps points at this same block, so a job stays
// readable after it ends and after the envelope has forgotten it.
struct Control {
  std::string name;
  uint64_t session = 0;
  Priority priority = Priority::Foreground;
  RetryPolicy policy;
  std::atomic<State> state{State::Queued};
  std::atomic<int> attempts{0};

  // Everything below belongs to the owner thread, apart from `due`, which a
  // handle may read from wherever the UI is being built.
  mutable std::mutex mutex;
  std::optional<Time> due;
  JobId pool_id = 0;
  bool in_pool = false;
  bool waiting = false;
  int next_attempt = 1;
  // Submits `next_attempt` to the pool; false when the queue is full.
  // Type-erased because one envelope holds jobs of many types.
  std::function<bool()> resubmit;
};

} // namespace detail

// A caller's view of one job. Copyable, and good for as long as anyone holds
// it. It cannot cancel the job on its own, because a handle may outlive the
// envelope and the pool inside it; Pool::cancel takes the handle instead.
class Handle {
  std::shared_ptr<detail::Control> control_;

  friend class Pool;
  explicit Handle(std::shared_ptr<detail::Control> control)
      : control_(std::move(control)) {}

public:
  Handle() = default;
  [[nodiscard]] explicit operator bool() const { return control_ != nullptr; }
  [[nodiscard]] const std::string &name() const {
    static const std::string empty;
    return control_ ? control_->name : empty;
  }
  [[nodiscard]] State state() const {
    return control_ ? control_->state.load() : State::Cancelled;
  }
  [[nodiscard]] bool terminal() const { return is_terminal(state()); }
  // Attempts a worker has actually started.
  [[nodiscard]] int attempts() const {
    return control_ ? control_->attempts.load() : 0;
  }
  [[nodiscard]] uint64_t session_generation() const {
    return control_ ? control_->session : 0;
  }
  // When pump() will resubmit it, while it is waiting out a backoff.
  [[nodiscard]] std::optional<Time> next_attempt_at() const {
    if (!control_) return std::nullopt;
    std::lock_guard lock(control_->mutex);
    return control_->due;
  }
};

class Pool {
  jobs::Pool pool_;
  std::thread::id owner_ = std::this_thread::get_id();
  uint64_t session_ = 1;
  std::vector<std::shared_ptr<detail::Control>> live_;
  bool shut_down_ = false;
  Time draining_at_{};
  DrainResult *draining_ = nullptr;

  void require_owner(const char *what) const {
    if (std::this_thread::get_id() == owner_) return;
    log_error("jobs::typed::Pool::{} called off the thread that created "
              "the pool",
              what);
    std::abort();
  }

  void prune() {
    std::erase_if(live_, [](const auto &control) {
      return is_terminal(control->state.load());
    });
  }

  static void clear_due(detail::Control &control) {
    std::lock_guard lock(control.mutex);
    control.due.reset();
  }

  // Ends a job without delivering it, and releases the work and delivery
  // captures the envelope was holding for a retry that will not happen.
  static void end(detail::Control &control, State state) {
    control.waiting = false;
    control.in_pool = false;
    clear_due(control);
    control.state = state;
    control.resubmit = nullptr;
  }

public:
  Pool(size_t threads, size_t queue_capacity)
      : pool_(threads, queue_capacity) {}
  Pool(const Pool &) = delete;
  Pool &operator=(const Pool &) = delete;
  ~Pool() { shutdown(); }

  [[nodiscard]] uint64_t session_generation() const { return session_; }
  [[nodiscard]] size_t waiting_to_retry() const {
    size_t waiting = 0;
    for (const auto &control : live_)
      if (control->waiting) waiting++;
    return waiting;
  }

  // Moves to a new session: the player logged out, the level unloaded, the
  // world was replaced. Jobs still in the pool keep their old stamp and
  // drain() drops their results by name, because the work may already be
  // finished and only the delivery is dangerous. A job waiting out a
  // backoff is different; nothing has run, so it is dropped here rather
  // than sent to the network on behalf of a session nobody is in.
  uint64_t begin_new_session() {
    require_owner("begin_new_session");
    if (shut_down_) return session_;
    session_++;
    for (const auto &control : live_) {
      if (!control->waiting) continue;
      log_warn("jobs: dropping the pending retry of '{}' from session {} "
               "(current {})",
               control->name, control->session, session_);
      end(*control, State::DroppedStaleSession);
    }
    prune();
    return session_;
  }

  // `work(stop_token)` runs on a worker and returns Result<T, E>.
  // `deliver(Result<T, Failure<E>>)` runs once, on the owner thread in
  // drain(), when the job succeeds or runs out of attempts. A cancelled or
  // stale job delivers nothing, and the handle says which of those it was.
  template <class Work, class Deliver>
  Result<Handle, Refusal> submit(std::string name, Work work, Deliver deliver,
                                 RetryPolicy policy = {},
                                 Priority priority = Priority::Foreground) {
    require_owner("submit");
    using WorkResult = std::invoke_result_t<Work &, std::stop_token>;
    using T = typename detail::result_traits<WorkResult>::value;
    using E = typename detail::result_traits<WorkResult>::error;
    static_assert(!std::is_void_v<T>, "a job must return its result");
    static_assert(std::is_invocable_v<Deliver &, Result<T, Failure<E>>>,
                  "deliver takes the job's Result<T, Failure<E>>");

    if (shut_down_)
      return typed::unexpected(Refusal{Refusal::Kind::ShutDown, name});

    policy.max_attempts = std::max(1, policy.max_attempts);
    auto control = std::make_shared<detail::Control>();
    control->name = std::move(name);
    control->session = session_;
    control->priority = priority;
    control->policy = policy;

    struct Attempt {
      int number;
      // Empty when the job was cancelled before the work could start.
      std::optional<Result<T, Failure<E>>> result;
    };
    auto work_ptr = std::make_shared<Work>(std::move(work));
    auto deliver_ptr = std::make_shared<Deliver>(std::move(deliver));
    std::weak_ptr<detail::Control> weak = control;

    control->resubmit = [this, weak, work_ptr, deliver_ptr] {
      auto control = weak.lock();
      if (!control) return false;
      const int number = control->next_attempt;
      const bool was_waiting = control->waiting;
      // Queued before the pool sees it, because a free worker can enter the
      // work and move the state on before submit() has even returned.
      control->state = State::Queued;

      auto id = pool_.submit(
          [control, work_ptr, number](std::stop_token stop) -> Attempt {
            auto expected = State::Queued;
            if (!control->state.compare_exchange_strong(expected,
                                                        State::Running))
              return {number, std::nullopt}; // cancelled in the gap
            control->attempts = number;
            Attempt attempt{number, std::nullopt};
            const auto run = [&] {
              auto result = (*work_ptr)(stop);
              if (result)
                attempt.result = Result<T, Failure<E>>(std::move(*result));
              else
                attempt.result = typed::unexpected(Failure<E>{
                    std::move(result.error()), {}, number});
            };
#if defined(__cpp_exceptions)
            try {
              run();
            } catch (const std::exception &e) {
              attempt.result = typed::unexpected(
                  Failure<E>{std::nullopt, e.what(), number});
            } catch (...) {
              attempt.result = typed::unexpected(Failure<E>{
                  std::nullopt,
                  "the work threw something that is not an exception",
                  number});
            }
#else
            run();
#endif
            // Only from Running: a job cancelled while it ran stays
            // cancelled, and the pool will drop this result anyway.
            expected = State::Running;
            control->state.compare_exchange_strong(
                expected, State::AwaitingDelivery);
            return attempt;
          },
          [this, control, deliver_ptr](Attempt attempt) {
            control->in_pool = false;
            if (!attempt.result || control->state.load() == State::Cancelled)
              return;
            if (control->session != session_) {
              log_warn("jobs: dropping '{}' from session {} (current {})",
                       control->name, control->session, session_);
              end(*control, State::DroppedStaleSession);
              if (draining_) draining_->dropped_stale++;
              return;
            }
            auto &result = *attempt.result;
            const auto &policy = control->policy;
            if (!result && attempt.number < policy.max_attempts &&
                (!result.error().threw() || policy.retry_thrown)) {
              control->next_attempt = attempt.number + 1;
              control->waiting = true;
              {
                std::lock_guard lock(control->mutex);
                control->due =
                    draining_at_ + backoff_after(policy, attempt.number);
              }
              control->state = State::WaitingToRetry;
              if (draining_) draining_->retries_scheduled++;
              return;
            }
            const State terminal =
                result ? State::Succeeded : State::Failed;
            end(*control, terminal);
            if (draining_) draining_->delivered++;
            (*deliver_ptr)(std::move(result));
          },
          control->priority);

      if (!id) {
        // The retry is not lost and has not spent an attempt. It keeps its
        // due time, so the next pump() tries again.
        control->waiting = was_waiting;
        control->state = was_waiting ? State::WaitingToRetry : State::Queued;
        return false;
      }
      control->pool_id = *id;
      control->in_pool = true;
      control->waiting = false;
      clear_due(*control);
      return true;
    };

    if (!control->resubmit())
      return typed::unexpected(
          Refusal{Refusal::Kind::QueueFull, control->name});
    live_.push_back(control);
    return Handle(std::move(control));
  }

  // Ends the job wherever it is. A waiting retry is forgotten, queued and
  // finished work comes out of the pool, and a running worker sees its stop
  // token. Cancelled is a promise that nothing will be delivered, not proof
  // that the worker has stopped; only shutdown() waits for that.
  void cancel(const Handle &handle) {
    require_owner("cancel");
    auto control = handle.control_;
    if (!control || is_terminal(control->state.load())) return;
    const bool in_pool = control->in_pool;
    const JobId pool_id = control->pool_id;
    end(*control, State::Cancelled);
    if (in_pool) pool_.cancel(pool_id);
    prune();
  }

  // Delivers finished attempts. `now` is when a failure is considered to
  // have happened, so a backoff is measured from the frame that saw it.
  // A callback may submit, cancel, or pump, but it may not drain again.
  DrainResult drain(Time now) {
    require_owner("drain");
    if (draining_) {
      log_error("jobs::typed::Pool::drain called from a delivery callback");
      std::abort();
    }
    DrainResult result;
    draining_at_ = now;
    draining_ = &result;
    pool_.drain();
    draining_ = nullptr;
    prune();
    return result;
  }
  DrainResult drain() { return drain(std::chrono::steady_clock::now()); }

  // Resubmits every retry that is due. Call it once a frame with the frame's
  // time; there is no sleeping thread behind it, which is what makes the
  // backoff times exact in a test and free in a game that is paused.
  PumpResult pump(Time now) {
    require_owner("pump");
    PumpResult result;
    if (shut_down_) return result;
    std::vector<std::shared_ptr<detail::Control>> due;
    for (const auto &control : live_) {
      if (!control->waiting) continue;
      std::lock_guard lock(control->mutex);
      if (control->due && *control->due <= now) due.push_back(control);
    }
    for (const auto &control : due) {
      if (!control->waiting || is_terminal(control->state.load())) continue;
      if (control->resubmit())
        result.resubmitted++;
      else
        result.queue_full++;
    }
    return result;
  }
  PumpResult pump() { return pump(std::chrono::steady_clock::now()); }

  // Pending retries are cancelled rather than rushed out, and every live
  // handle ends cancelled, including one whose work had already finished
  // undrained. Then the pool stops its workers and joins them.
  void shutdown() {
    if (shut_down_) return;
    require_owner("shutdown");
    shut_down_ = true;
    for (const auto &control : live_)
      if (!is_terminal(control->state.load()))
        end(*control, State::Cancelled);
    live_.clear();
    pool_.shutdown();
  }
};

} // namespace afterhours::jobs::typed
