#pragma once

// Typed jobs over jobs::Pool: bounded retry, one owner-thread delivery, sessions.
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

enum class State {
  Queued,
  Running,
  AwaitingDelivery,
  WaitingToRetry,
  Succeeded,
  Failed,
  Cancelled,
  DroppedStaleSession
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
  int max_attempts = 1; // 1 means no retries
  std::chrono::milliseconds first_backoff{250};
  double backoff_multiplier = 2.0;
  std::chrono::milliseconds max_backoff{30'000};

  // Throws are terminal unless the callee throws for transient reasons.
  bool retry_thrown = false;
};

// Wait after a 1-based attempt failed; pure, so callers can show it.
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

// A throw leaves error empty; the envelope can't invent an E.
template <class E> struct Failure {
  std::optional<E> error;
  std::string thrown;
  int attempts = 0;

  [[nodiscard]] bool threw() const { return !error.has_value(); }
};

// A full queue refuses by name instead of parking work without a bound.
struct Refusal {
  enum class Kind { QueueFull, ShutDown };
  Kind kind;
  std::string name;
};

struct DrainResult {
  size_t delivered = 0;
  size_t retries_scheduled = 0;
  size_t dropped_stale = 0;
};

struct PumpResult {
  size_t resubmitted = 0;
  size_t queue_full = 0;
};

namespace detail {

template <class> struct result_traits;
template <class T, class E> struct result_traits<Result<T, E>> {
  using value = T;
  using error = E;
};

struct Control {
  std::string name;
  uint64_t session = 0;
  Priority priority = Priority::Foreground;
  RetryPolicy policy;
  std::atomic<State> state{State::Queued};
  std::atomic<int> attempts{0};

  // Owner-thread only below, apart from due, which handles may read.
  mutable std::mutex mutex;
  std::optional<Time> due;
  JobId pool_id = 0;
  bool in_pool = false;
  bool waiting = false;
  int next_attempt = 1;
  // False when the queue is full.
  std::function<bool()> resubmit;
};

} // namespace detail

// May outlive the pool, so Pool::cancel takes the handle.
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
  [[nodiscard]] int attempts() const {
    return control_ ? control_->attempts.load() : 0;
  }
  [[nodiscard]] uint64_t session_generation() const {
    return control_ ? control_->session : 0;
  }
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
    return static_cast<size_t>(std::count_if(
        live_.begin(), live_.end(),
        [](const auto &control) { return control->waiting; }));
  }

  // Pending retries drop here; in-pool results drop at drain.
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

  // deliver runs once on the owner thread; cancelled/stale jobs get nothing.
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
      // Queued first: a free worker can start before submit() returns.
      control->state = State::Queued;

      auto id = pool_.submit(
          [control, work_ptr, number](std::stop_token stop) -> Attempt {
            auto expected = State::Queued;
            if (!control->state.compare_exchange_strong(expected,
                                                        State::Running))
              return {number, std::nullopt};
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
            // Compare-exchange so a job cancelled mid-run stays cancelled.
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
        // The retry keeps its due time and its unspent attempt.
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

  // Promises no delivery, not that the worker stopped; shutdown waits.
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

  // Backoff runs from now; callbacks may submit/cancel/pump, not drain.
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

  // Every live handle ends cancelled, undrained results included.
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
