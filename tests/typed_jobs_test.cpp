// typed_jobs_test.cpp
// The typed envelope over jobs::Pool: state a caller can read, a bounded
// retry with an exact backoff, and results dropped when their session ends.
//
// Workers are held on gates and time is a value the test passes to pump()
// and drain(), so nothing here sleeps to synchronise and every backoff time
// can be stated to the millisecond.

#include <afterhours/src/plugins/typed_jobs.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace afterhours;
namespace typed = jobs::typed;
using std::chrono::milliseconds;

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

// The test's clock. Jobs measure backoff from the drain() that saw a
// failure, so a run starts at at(0) and steps by hand.
static typed::Time at(int64_t ms) { return typed::Time{} + milliseconds(ms); }

// Holds a worker still until the test lets it go, or until its stop token
// fires. The stop callback takes the mutex, because a notify that races the
// predicate check is a wakeup nobody receives.
struct Gate {
  std::mutex mutex;
  std::condition_variable changed;
  bool entered = false;
  bool exited = false;
  bool open = false;
  bool saw_stop = false;

  void hold(std::stop_token stop) {
    std::unique_lock lock(mutex);
    entered = true;
    changed.notify_all();
    std::stop_callback wake(stop, [this] {
      std::lock_guard held(mutex);
      changed.notify_all();
    });
    changed.wait(lock, [&] { return open || stop.stop_requested(); });
    saw_stop = stop.stop_requested();
    exited = true;
    changed.notify_all();
  }
  void release() {
    {
      std::lock_guard lock(mutex);
      open = true;
    }
    changed.notify_all();
  }
  void wait_for(bool Gate::*flag) {
    std::unique_lock lock(mutex);
    changed.wait(lock, [&] { return this->*flag; });
  }
  bool get(bool Gate::*flag) {
    std::lock_guard lock(mutex);
    return this->*flag;
  }
};

// State lives in an atomic the worker writes, so the test waits on the value
// itself rather than on a duration it hopes was long enough.
static bool wait_for_state(const typed::Handle &handle, typed::State wanted) {
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(5);
  while (handle.state() != wanted) {
    if (std::chrono::steady_clock::now() > deadline) return false;
    std::this_thread::yield();
  }
  return true;
}

// A worker marks its attempt finished just before the pool puts it in the
// mailbox, so one drain() is not guaranteed to see an attempt the state
// already shows. The test drains until the attempts it is waiting for have
// landed, always passing the same time, which keeps every backoff measured
// from the moment the test chose.
static typed::DrainResult drain_until(typed::Pool &pool, typed::Time now,
                                      size_t attempts) {
  typed::DrainResult total;
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(5);
  const auto landed = [&] {
    return total.delivered + total.retries_scheduled + total.dropped_stale;
  };
  while (landed() < attempts &&
         std::chrono::steady_clock::now() < deadline) {
    const auto drained = pool.drain(now);
    total.delivered += drained.delivered;
    total.retries_scheduled += drained.retries_scheduled;
    total.dropped_stale += drained.dropped_stale;
    std::this_thread::yield();
  }
  return total;
}

struct Http {
  int status;
  int attempt;
};
using IntResult = typed::Result<int, Http>;
using Delivered = typed::Result<int, typed::Failure<Http>>;

static typed::RetryPolicy retries(int attempts) {
  return {.max_attempts = attempts,
          .first_backoff = milliseconds(100),
          .backoff_multiplier = 2.0,
          .max_backoff = milliseconds(250)};
}

static void states_in_order() {
  Gate blocker_gate, gate;
  int delivered = 0;
  int value = 0;
  std::vector<typed::State> seen;
  typed::Pool pool(1, 8);

  auto blocker = pool.submit(
      "blocker",
      [&](std::stop_token stop) -> IntResult {
        blocker_gate.hold(stop);
        return 0;
      },
      [](Delivered) {});
  check(blocker.has_value(), "the blocker is accepted");
  blocker_gate.wait_for(&Gate::entered);

  auto job = pool.submit(
      "battle request",
      [&](std::stop_token stop) -> IntResult {
        gate.hold(stop);
        return 42;
      },
      [&](Delivered result) {
        delivered++;
        if (result) value = *result;
      });
  check(job.has_value(), "a job with room in the queue is accepted");
  seen.push_back(job->state()); // the only worker is busy, so this is queued
  check(job->name() == "battle request", "the handle carries the name");
  check(job->attempts() == 0, "a queued job has started no attempts");
  check(!job->terminal(), "a queued job is not terminal");
  check(job->session_generation() == 1, "and it is stamped with the session");

  blocker_gate.release();
  gate.wait_for(&Gate::entered);
  seen.push_back(job->state());
  check(job->attempts() == 1, "the attempt counts once the work starts");
  check(delivered == 0, "nothing is delivered while the work runs");

  gate.release();
  check(wait_for_state(*job, typed::State::AwaitingDelivery),
        "a finished attempt waits for the owner thread");
  seen.push_back(job->state());
  check(delivered == 0, "finishing the work is not delivering it");

  const auto drained = drain_until(pool, at(0), 2);
  seen.push_back(job->state());
  check(drained.delivered == 2, "drain delivers the blocker and the job");
  check(delivered == 1 && value == 42, "the result arrives once, whole");
  check(job->terminal(), "success is terminal");
  check(seen == std::vector<typed::State>{typed::State::Queued,
                                          typed::State::Running,
                                          typed::State::AwaitingDelivery,
                                          typed::State::Succeeded},
        "the states come in order");
  check(std::string(typed::state_name(job->state())) == "succeeded",
        "a state can be shown to a person");
}

static void retry_succeeds_on_a_later_attempt() {
  std::atomic<int> calls = 0;
  int delivered = 0;
  int value = 0;
  typed::Pool pool(1, 8);
  auto job = pool.submit(
      "battle request",
      [&](std::stop_token) -> IntResult {
        const int call = ++calls;
        if (call < 3) return typed::unexpected(Http{503, call});
        return 7;
      },
      [&](Delivered result) {
        delivered++;
        if (result) value = *result;
      },
      retries(4));

  check(wait_for_state(*job, typed::State::AwaitingDelivery), "attempt 1 ends");
  auto drained = drain_until(pool, at(0), 1);
  check(drained.delivered == 0 && drained.retries_scheduled == 1,
        "a failure with attempts left is scheduled, not delivered");
  check(job->state() == typed::State::WaitingToRetry,
        "the handle says it is waiting");
  check(job->next_attempt_at() == at(100), "due exactly one backoff later");
  check(pool.waiting_to_retry() == 1, "the envelope owns the waiting retry");
  check(delivered == 0, "the caller has not been bothered yet");

  check(pool.pump(at(99)).resubmitted == 0, "a millisecond early is early");
  check(calls == 1, "and no attempt was spent");
  check(pool.pump(at(100)).resubmitted == 1, "due means due");
  check(!job->next_attempt_at().has_value(),
        "a resubmitted job is not waiting for anything");

  check(wait_for_state(*job, typed::State::AwaitingDelivery), "attempt 2 ends");
  drain_until(pool, at(100), 1);
  check(job->next_attempt_at() == at(300),
        "the second backoff is double the first");
  check(pool.pump(at(299)).resubmitted == 0, "still early");
  check(pool.pump(at(300)).resubmitted == 1, "attempt 3 goes out");

  check(wait_for_state(*job, typed::State::AwaitingDelivery), "attempt 3 ends");
  drained = drain_until(pool, at(300), 1);
  check(job->state() == typed::State::Succeeded, "the third attempt wins");
  check(drained.delivered == 1 && delivered == 1 && value == 7,
        "one delivery, with the successful value");
  check(job->attempts() == 3, "three attempts started");
  check(pool.waiting_to_retry() == 0, "nothing is left waiting");
  check(pool.pump(at(100000)).resubmitted == 0,
        "a finished job never comes back");
}

static void retries_run_out_with_the_last_error() {
  check(typed::backoff_after(retries(9), 1) == milliseconds(100),
        "backoff after attempt 1");
  check(typed::backoff_after(retries(9), 2) == milliseconds(200),
        "backoff after attempt 2");
  check(typed::backoff_after(retries(9), 3) == milliseconds(250),
        "the cap bites instead of 400");
  check(typed::backoff_after(retries(9), 8) == milliseconds(250),
        "and it keeps biting");

  std::atomic<int> calls = 0;
  int delivered = 0;
  int status = 0;
  int error_attempt = 0;
  int failure_attempts = 0;
  bool threw = true;
  typed::Pool pool(1, 8);
  auto job = pool.submit(
      "battle request",
      [&](std::stop_token) -> IntResult {
        const int call = ++calls;
        return typed::unexpected(Http{500 + call, call});
      },
      [&](Delivered result) {
        delivered++;
        if (!result && result.error().error) {
          status = result.error().error->status;
          error_attempt = result.error().error->attempt;
        }
        if (!result) {
          failure_attempts = result.error().attempts;
          threw = result.error().threw();
        }
      },
      retries(4));

  // 0 -> 100 -> 300 -> 550, where the last gap is the cap rather than 400.
  const int64_t schedule[] = {0, 100, 300, 550};
  for (int i = 0; i < 4; i++) {
    if (i > 0)
      check(pool.pump(at(schedule[i])).resubmitted == 1, "the retry goes out");
    check(wait_for_state(*job, typed::State::AwaitingDelivery),
          "the attempt ends");
    drain_until(pool, at(schedule[i]), 1);
    if (i < 3)
      check(job->next_attempt_at() == at(schedule[i + 1]),
            "the next attempt is due exactly when the policy says");
  }

  check(job->state() == typed::State::Failed,
        "running out of attempts is a terminal state");
  check(calls == 4 && job->attempts() == 4, "the bound is the bound");
  check(delivered == 1, "the caller hears about it once");
  check(status == 504 && error_attempt == 4,
        "the last attempt's error survives, not the first");
  check(failure_attempts == 4, "the failure says how hard it tried");
  check(!threw, "the work's own error is not a throw");
  check(pool.pump(at(100000)).resubmitted == 0,
        "a failed job is not retried every frame");
}

static void stale_sessions_are_dropped() {
  Gate gate;
  std::atomic<int> calls = 0;
  int delivered = 0;
  typed::Pool pool(1, 8);

  auto job = pool.submit(
      "battle request",
      [&](std::stop_token stop) -> IntResult {
        gate.hold(stop);
        return 1;
      },
      [&](Delivered) { delivered++; });
  gate.wait_for(&Gate::entered);
  check(pool.begin_new_session() == 2, "the session moves on");
  check(pool.session_generation() == 2, "and the pool agrees");
  gate.release();
  check(wait_for_state(*job, typed::State::AwaitingDelivery),
        "the dead session's work still finishes");

  const auto drained = drain_until(pool, at(0), 1);
  check(drained.dropped_stale == 1 && drained.delivered == 0,
        "the result is dropped at delivery");
  check(delivered == 0, "the callback never ran");
  check(job->state() == typed::State::DroppedStaleSession,
        "the handle says why, by name");
  check(job->name() == "battle request" && job->session_generation() == 1,
        "and which job from which session it was");

  auto fresh = pool.submit(
      "next battle", [](std::stop_token) -> IntResult { return 2; },
      [&](Delivered) { delivered++; });
  check(fresh->session_generation() == 2, "new work gets the new stamp");
  check(wait_for_state(*fresh, typed::State::AwaitingDelivery), "it runs");
  drain_until(pool, at(0), 1);
  check(delivered == 1, "the live session is not punished");

  // A retry that has not run yet should not be sent on behalf of a session
  // nobody is in, so it goes when the session does.
  auto waiting = pool.submit(
      "upload",
      [&](std::stop_token) -> IntResult {
        calls++;
        return typed::unexpected(Http{503, 1});
      },
      [&](Delivered) { delivered++; }, retries(4));
  check(wait_for_state(*waiting, typed::State::AwaitingDelivery),
        "the upload fails");
  drain_until(pool, at(0), 1);
  check(waiting->state() == typed::State::WaitingToRetry, "a retry is pending");
  pool.begin_new_session();
  check(waiting->state() == typed::State::DroppedStaleSession,
        "the pending retry goes with its session");
  check(pool.waiting_to_retry() == 0, "nothing is waiting");
  check(pool.pump(at(100000)).resubmitted == 0 && calls == 1,
        "and the network never hears about it");
}

static void cancels_wherever_the_job_is() {
  std::atomic<int> calls = 0;
  int delivered = 0;
  Gate blocker_gate, running_gate;
  std::atomic<bool> queued_ran = false;
  typed::Pool pool(1, 8);

  auto waiting = pool.submit(
      "upload",
      [&](std::stop_token) -> IntResult {
        calls++;
        return typed::unexpected(Http{503, 1});
      },
      [&](Delivered) { delivered++; }, retries(4));
  check(wait_for_state(*waiting, typed::State::AwaitingDelivery), "it fails");
  drain_until(pool, at(0), 1);
  check(waiting->state() == typed::State::WaitingToRetry,
        "it is waiting out its backoff");
  pool.cancel(*waiting);
  check(waiting->state() == typed::State::Cancelled,
        "cancel during backoff ends it");
  check(!waiting->next_attempt_at().has_value(), "with no due time left");
  check(pool.pump(at(100000)).resubmitted == 0 && calls == 1,
        "and the retry never happens");

  auto blocker = pool.submit(
      "blocker",
      [&](std::stop_token stop) -> IntResult {
        blocker_gate.hold(stop);
        return 0;
      },
      [](Delivered) {});
  blocker_gate.wait_for(&Gate::entered);
  auto queued = pool.submit(
      "queued",
      [&](std::stop_token) -> IntResult {
        queued_ran = true;
        return 1;
      },
      [&](Delivered) { delivered++; });
  check(queued->state() == typed::State::Queued,
        "it is queued behind the blocker");
  pool.cancel(*queued);
  check(queued->state() == typed::State::Cancelled,
        "cancel while queued ends it");
  blocker_gate.release();
  check(wait_for_state(*blocker, typed::State::AwaitingDelivery),
        "the blocker finishes");
  drain_until(pool, at(0), 1);
  check(!queued_ran, "a job cancelled while queued never runs");

  auto running = pool.submit(
      "long fetch",
      [&](std::stop_token stop) -> IntResult {
        running_gate.hold(stop);
        return 2;
      },
      [&](Delivered) { delivered++; });
  running_gate.wait_for(&Gate::entered);
  check(running->state() == typed::State::Running, "it is running");
  pool.cancel(*running);
  check(running->state() == typed::State::Cancelled,
        "cancel while running ends it at once");
  running_gate.wait_for(&Gate::exited);
  check(running_gate.get(&Gate::saw_stop), "the worker saw its stop token");
  check(running->state() == typed::State::Cancelled,
        "the finishing worker does not resurrect it");
  check(pool.drain(at(0)).delivered == 0, "nothing is delivered");
  check(delivered == 0, "no cancelled job ever called back");

  pool.cancel(*running);
  check(running->state() == typed::State::Cancelled,
        "cancelling twice is nothing");

  auto finished = pool.submit("finished",
                              [](std::stop_token) -> IntResult { return 3; },
                              [&](Delivered) { delivered++; });
  check(wait_for_state(*finished, typed::State::AwaitingDelivery),
        "it finishes undrained");
  pool.cancel(*finished);
  check(finished->state() == typed::State::Cancelled,
        "cancel before delivery ends it too");
  check(pool.drain(at(0)).delivered == 0 && delivered == 0,
        "and its result goes nowhere");
}

static void a_full_queue_says_so() {
  Gate gate;
  int delivered = 0;
  typed::Pool pool(1, 2);
  auto blocker = pool.submit(
      "blocker",
      [&](std::stop_token stop) -> IntResult {
        gate.hold(stop);
        return 0;
      },
      [](Delivered) {});
  gate.wait_for(&Gate::entered);
  auto first = pool.submit("first",
                           [](std::stop_token) -> IntResult { return 1; },
                           [&](Delivered) { delivered++; });
  auto second = pool.submit("second",
                            [](std::stop_token) -> IntResult { return 2; },
                            [&](Delivered) { delivered++; });
  check(first && second, "the queue takes what it has room for");

  auto refused = pool.submit("overflow",
                             [](std::stop_token) -> IntResult { return 3; },
                             [&](Delivered) { delivered++; });
  check(!refused, "a full queue refuses");
  check(refused.error().kind == typed::Refusal::Kind::QueueFull,
        "and it says the queue was the reason");
  check(refused.error().name == "overflow", "naming the job it refused");

  gate.release();
  check(wait_for_state(*second, typed::State::AwaitingDelivery),
        "the queue drains");
  drain_until(pool, at(0), 3);
  auto again = pool.submit("overflow",
                           [](std::stop_token) -> IntResult { return 3; },
                           [&](Delivered) { delivered++; });
  check(again.has_value(), "the caller can offer it again once there is room");
  check(wait_for_state(*again, typed::State::AwaitingDelivery), "it runs");
  drain_until(pool, at(0), 1);
  check(delivered == 3, "everything accepted was delivered");
  (void)blocker;
}

static void a_retry_waiting_for_room_is_not_lost() {
  Gate gate;
  std::atomic<int> calls = 0;
  int delivered = 0;
  typed::Pool pool(1, 1);
  auto job = pool.submit(
      "battle request",
      [&](std::stop_token) -> IntResult {
        if (++calls == 1) return typed::unexpected(Http{503, 1});
        return 9;
      },
      [&](Delivered) { delivered++; }, retries(4));
  check(wait_for_state(*job, typed::State::AwaitingDelivery),
        "attempt 1 fails");
  drain_until(pool, at(0), 1);
  check(job->next_attempt_at() == at(100), "the retry is due at 100");

  auto blocker = pool.submit(
      "blocker",
      [&](std::stop_token stop) -> IntResult {
        gate.hold(stop);
        return 0;
      },
      [](Delivered) {});
  gate.wait_for(&Gate::entered);
  auto filler = pool.submit("filler",
                            [](std::stop_token) -> IntResult { return 1; },
                            [](Delivered) {});
  check(filler.has_value(), "the one queue slot is taken");

  const auto pumped = pool.pump(at(100));
  check(pumped.resubmitted == 0 && pumped.queue_full == 1,
        "pump reports the retry it had no room for");
  check(job->state() == typed::State::WaitingToRetry,
        "the job goes back to waiting");
  check(job->next_attempt_at() == at(100), "keeping its due time");
  check(job->attempts() == 1 && calls == 1,
        "a full queue does not spend an attempt");

  gate.release();
  check(wait_for_state(*filler, typed::State::AwaitingDelivery),
        "room frees up");
  drain_until(pool, at(100), 2);
  check(pool.pump(at(100)).resubmitted == 1,
        "the next pump sends the retry");
  check(wait_for_state(*job, typed::State::AwaitingDelivery), "attempt 2 runs");
  drain_until(pool, at(100), 1);
  check(job->state() == typed::State::Succeeded && delivered == 1,
        "and the job the queue turned away still finishes");
  (void)blocker;
}

static void throws_are_terminal_unless_the_policy_says_otherwise() {
  std::atomic<int> calls = 0;
  std::string thrown;
  int attempts = 0;
  bool threw = false;
  typed::Pool pool(1, 8);

  auto buggy = pool.submit(
      "buggy",
      [&](std::stop_token) -> IntResult {
        calls++;
        throw std::runtime_error("the parser ate a bracket");
      },
      [&](Delivered result) {
        if (!result) {
          thrown = result.error().thrown;
          attempts = result.error().attempts;
          threw = result.error().threw();
        }
      },
      retries(4));
  check(wait_for_state(*buggy, typed::State::AwaitingDelivery),
        "a throw does not take the worker with it");
  drain_until(pool, at(0), 1);
  check(buggy->state() == typed::State::Failed && calls == 1,
        "a throw is terminal by default, whatever the bound");
  check(threw && thrown == "the parser ate a bracket",
        "the exception's words are the failure");
  check(attempts == 1, "after one attempt");

  auto odd = pool.submit(
      "odd",
      [](std::stop_token) -> IntResult { throw 42; },
      [&](Delivered result) {
        if (!result) thrown = result.error().thrown;
      });
  check(wait_for_state(*odd, typed::State::AwaitingDelivery),
        "throwing an int is survivable");
  drain_until(pool, at(0), 1);
  check(odd->state() == typed::State::Failed && !thrown.empty(),
        "with something to read");

  std::atomic<int> flaky_calls = 0;
  auto policy = retries(3);
  policy.retry_thrown = true;
  auto flaky = pool.submit(
      "flaky client",
      [&](std::stop_token) -> IntResult {
        if (++flaky_calls == 1) throw std::runtime_error("socket closed");
        return 5;
      },
      [](Delivered) {}, policy);
  check(wait_for_state(*flaky, typed::State::AwaitingDelivery), "it throws");
  drain_until(pool, at(0), 1);
  check(flaky->state() == typed::State::WaitingToRetry,
        "a policy that retries throws schedules one");
  check(pool.pump(at(100)).resubmitted == 1, "the retry goes out");
  check(wait_for_state(*flaky, typed::State::AwaitingDelivery), "it runs");
  drain_until(pool, at(100), 1);
  check(flaky->state() == typed::State::Succeeded, "and it can still succeed");
}

static void shutdown_ends_everything() {
  Gate gate;
  int delivered = 0;
  typed::Pool pool(1, 8);
  auto waiting = pool.submit(
      "upload",
      [&](std::stop_token) -> IntResult {
        return typed::unexpected(Http{503, 1});
      },
      [&](Delivered) { delivered++; }, retries(4));
  check(wait_for_state(*waiting, typed::State::AwaitingDelivery), "it fails");
  drain_until(pool, at(0), 1);

  auto running = pool.submit(
      "long fetch",
      [&](std::stop_token stop) -> IntResult {
        gate.hold(stop);
        return 1;
      },
      [&](Delivered) { delivered++; });
  gate.wait_for(&Gate::entered);
  auto queued = pool.submit("queued",
                            [](std::stop_token) -> IntResult { return 2; },
                            [&](Delivered) { delivered++; });

  pool.shutdown();
  check(gate.get(&Gate::saw_stop), "shutdown stops the worker before joining");
  check(waiting->state() == typed::State::Cancelled,
        "a pending retry is cancelled, not rushed out");
  check(running->state() == typed::State::Cancelled &&
            queued->state() == typed::State::Cancelled,
        "every live handle ends, none is left reading as running");
  check(pool.waiting_to_retry() == 0, "nothing is waiting");
  check(pool.pump(at(100000)).resubmitted == 0,
        "pump after shutdown is nothing");
  check(pool.drain(at(0)).delivered == 0 && delivered == 0,
        "nothing is delivered after shutdown");

  auto refused = pool.submit("too late",
                             [](std::stop_token) -> IntResult { return 3; },
                             [](Delivered) {});
  check(!refused && refused.error().kind == typed::Refusal::Kind::ShutDown,
        "a late submission is refused for the real reason");
  check(refused.error().name == "too late", "by name");
}

static void many_job_types_share_one_pool() {
  int pixels = 0;
  std::string problem;
  typed::Pool pool(2, 8);

  auto image = pool.submit(
      "thumbnail",
      [](std::stop_token)
          -> typed::Result<std::unique_ptr<int>, std::string> {
        return std::make_unique<int>(64);
      },
      [&](typed::Result<std::unique_ptr<int>, typed::Failure<std::string>>
              result) {
        if (result) pixels = **result;
      });
  auto name = pool.submit(
      "profile",
      [](std::stop_token) -> typed::Result<std::string, Http> {
        return typed::unexpected(Http{404, 1});
      },
      [&](typed::Result<std::string, typed::Failure<Http>> result) {
        if (!result && result.error().error)
          problem = std::to_string(result.error().error->status);
      });
  check(wait_for_state(*image, typed::State::AwaitingDelivery),
        "the image lands");
  check(wait_for_state(*name, typed::State::AwaitingDelivery),
        "the profile does not");
  const auto drained = drain_until(pool, at(0), 2);
  check(drained.delivered == 2, "both are delivered together");
  check(pixels == 64, "a move-only result is handed over");
  check(problem == "404", "and the other job kept its own error type");

  // A policy a caller filled in badly still describes a job.
  auto clamped = pool.submit(
      "clamped",
      [](std::stop_token) -> IntResult {
        return typed::unexpected(Http{500, 1});
      },
      [](Delivered) {}, typed::RetryPolicy{.max_attempts = 0});
  check(wait_for_state(*clamped, typed::State::AwaitingDelivery),
        "it runs once");
  drain_until(pool, at(0), 1);
  check(clamped->state() == typed::State::Failed && clamped->attempts() == 1,
        "zero attempts means one");
}

int main() {
  printf("Running typed jobs tests...\n\n");
  states_in_order();
  retry_succeeds_on_a_later_attempt();
  retries_run_out_with_the_last_error();
  stale_sessions_are_dropped();
  cancels_wherever_the_job_is();
  a_full_queue_says_so();
  a_retry_waiting_for_room_is_not_lost();
  throws_are_terminal_unless_the_policy_says_otherwise();
  shutdown_ends_everything();
  many_job_types_share_one_pool();
  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
