#include <afterhours/src/plugins/jobs.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <stop_token>
#include <string>
#include <vector>

using namespace afterhours;

static int checks_run = 0, checks_passed = 0;
static void check(bool c, const char *what) {
  checks_run++;
  if (c) checks_passed++;
  else std::fprintf(stderr, "  FAIL: %s\n", what);
}

// No sleep is synchronisation here. A Gate's work says it started, then
// waits on a condition variable until the test releases it or its stop
// token fires a callback. Every wait is bounded so a regression fails the
// test instead of hanging CI, but the bound never decides a race: with one
// worker, a blocked sentinel starting proves everything queued before it
// already finished and the mailbox already accepted or refused it.
struct Gate {
  std::mutex mutex;
  std::condition_variable cv;
  bool started = false, open = false, stop_seen = false;
  std::atomic<int> ran{0};

  auto work(int value = 0) {
    return [this, value](std::stop_token stop) {
      ran++;
      std::unique_lock lock(mutex);
      started = true;
      cv.notify_all();
      std::stop_callback on_stop(stop, [this] {
        {
          std::lock_guard guard(mutex);
          stop_seen = true;
        }
        cv.notify_all();
      });
      cv.wait(lock, [&] { return open || stop_seen; });
      return value;
    };
  }
  bool wait_started() {
    std::unique_lock lock(mutex);
    return cv.wait_for(lock, std::chrono::seconds(5),
                       [&] { return started; });
  }
  bool saw_stop() {
    std::lock_guard lock(mutex);
    return stop_seen;
  }
  bool wait_stop() {
    std::unique_lock lock(mutex);
    return cv.wait_for(lock, std::chrono::seconds(5),
                       [&] { return stop_seen; });
  }
  void release() {
    {
      std::lock_guard lock(mutex);
      open = true;
    }
    cv.notify_all();
  }
};

static auto value_work(int v, std::atomic<int> *ran = nullptr) {
  return [v, ran](std::stop_token) {
    if (ran) (*ran)++;
    return v;
  };
}

// A blocked unkeyed sentinel behind everything else in a one-worker pool.
// Its start is the barrier; the caller drains while it still holds the
// worker, so the mailbox cannot change under drain().
static bool barrier(jobs::Pool &pool, Gate &sentinel,
                    std::vector<int> &sentinels, int mark = -1) {
  if (!pool.submit(sentinel.work(mark),
                   [&](int v) { sentinels.push_back(v); }))
    return false;
  return sentinel.wait_started();
}

static void queued_supersede_never_runs() {
  Gate blocker, sentinel;
  std::atomic<int> old_ran{0}, unkeyed_ran{0};
  std::vector<int> delivered, sentinels;
  jobs::Pool pool(1, 8);
  pool.submit(blocker.work(-100), [&](int) {});
  check(blocker.wait_started(), "blocker starts");
  auto old = pool.submit_replacing("pane", value_work(1, &old_ran),
                                   [&](int v) { delivered.push_back(v); });
  pool.submit(value_work(50, &unkeyed_ran),
              [&](int v) { delivered.push_back(v); });
  auto newest = pool.submit_replacing("pane", value_work(2),
                                      [&](int v) { delivered.push_back(v); });
  check(old && newest && *newest != *old, "replacement gets a fresh id");
  pool.cancel(*old);
  check(pool.has_key("pane"),
        "cancelling a superseded id cannot disturb its replacement");
  blocker.release();
  check(barrier(pool, sentinel, sentinels), "sentinel starts");
  check(pool.drain() == 3, "blocker, unkeyed job and replacement deliver");
  check(old_ran == 0, "a superseded queued job never runs");
  check(unkeyed_ran == 1, "unkeyed work is unaffected");
  check(delivered == std::vector<int>({50, 2}),
        "only the replacement delivers for the key");
  check(!pool.has_key("pane"), "delivery frees a replacing key");
  sentinel.release();
}

static void running_supersede_stops_and_drops() {
  Gate running, sentinel;
  std::vector<int> delivered, sentinels;
  jobs::Pool pool(1, 8);
  pool.submit_replacing("pane", running.work(1),
                        [&](int v) { delivered.push_back(v); });
  check(running.wait_started(), "first load runs");
  check(pool.submit_replacing("pane", value_work(2),
                              [&](int v) { delivered.push_back(v); })
            .has_value(),
        "replacing a running job is accepted");
  check(running.wait_stop(), "the running job's stop token fires");
  check(barrier(pool, sentinel, sentinels), "sentinel starts");
  check(pool.drain() == 1, "the superseded result never reaches the mailbox");
  check(delivered == std::vector<int>({2}),
        "a running supersede delivers only the newest");
  sentinel.release();
}

static void a_b_a_delivers_only_last_a() {
  // Each load finishes into the mailbox before the next switch, which is
  // the hard case: the old A's result exists, undrained, when the key
  // comes back around to A.
  Gate s1, s2, s3;
  std::vector<int> panes, sentinels;
  jobs::Pool pool(1, 8);
  auto put = [&](int v) { panes.push_back(v); };
  pool.submit_replacing("pane", value_work(1), put); // A, first visit
  check(barrier(pool, s1, sentinels, 101), "A is in the mailbox");
  pool.submit_replacing("pane", value_work(2), put); // switch to B
  s1.release();
  check(barrier(pool, s2, sentinels, 102), "B is in the mailbox");
  pool.submit_replacing("pane", value_work(3), put); // back to A, fresh load
  s2.release();
  check(barrier(pool, s3, sentinels, 103), "last A is in the mailbox");
  size_t drained = pool.drain();
  check(panes == std::vector<int>({3}), "A -> B -> A delivers only the last A");
  check(sentinels == std::vector<int>({101, 102}),
        "unkeyed results between the switches still deliver");
  check(drained == 3, "drain counts deliveries, not refused stale results");
  s3.release();
}

static void shared_key_table() {
  Gate blocker, sentinel;
  std::atomic<int> keyed_old{0}, duplicate{0};
  std::vector<int> delivered, sentinels;
  jobs::Pool pool(1, 8);
  pool.submit(blocker.work(), [](int) {});
  check(blocker.wait_started(), "blocker starts");
  // submit_replacing supersedes a live submit_keyed job.
  pool.submit_keyed("k1", value_work(1, &keyed_old),
                    [&](int v) { delivered.push_back(v); });
  pool.submit_replacing("k1", value_work(2),
                        [&](int v) { delivered.push_back(v); });
  // submit_keyed on a live replacing key keeps first-wins: same id back,
  // its own work dropped.
  auto replacing = pool.submit_replacing(
      "k2", value_work(3), [&](int v) { delivered.push_back(v); });
  auto dup = pool.submit_keyed("k2", value_work(4, &duplicate),
                               [&](int v) { delivered.push_back(v); });
  check(dup == replacing,
        "submit_keyed returns a live replacing job's id, first-wins");
  blocker.release();
  check(barrier(pool, sentinel, sentinels), "sentinel starts");
  pool.drain();
  check(keyed_old == 0, "a superseded submit_keyed job never runs");
  check(duplicate == 0, "the first-wins duplicate's work is dropped");
  check(delivered == std::vector<int>({2, 3}),
        "one shared table: replacement and original each deliver once");
  sentinel.release();
}

static void capacity_refusal_claims_nothing() {
  {
    Gate running, tail;
    std::vector<int> delivered, sentinels;
    jobs::Pool pool(1, 2);
    auto first = pool.submit_replacing("pane", running.work(1),
                                       [&](int v) { delivered.push_back(v); });
    check(running.wait_started(), "keyed job runs");
    pool.submit(value_work(50), [&](int v) { delivered.push_back(v); });
    pool.submit(tail.work(51), [&](int) {}); // queue is now full
    check(!pool.submit_replacing("pane", value_work(2),
                                 [&](int v) { delivered.push_back(v); }),
          "a full queue refuses replacing a running job");
    check(!pool.submit_replacing("fresh", value_work(9), [](int) {}),
          "a full queue refuses a fresh key");
    check(!pool.has_key("fresh"), "the refusal claims no fresh key");
    check(pool.has_key("pane"), "the refusal leaves the old key in place");
    check(!running.saw_stop(),
          "the refusal does not stop the running job it failed to replace");
    check(pool.submit_keyed("pane", value_work(7), [](int) {}) == first,
          "the key still points at the original job");
    running.release();
    check(tail.wait_started(), "tail starts, so the original finished");
    pool.drain();
    check(delivered == std::vector<int>({1, 50}),
          "the unreplaced original still delivers");
    tail.release();
    (void)sentinels;
  }
  {
    // The one slot the replacement needs is the superseded job's own.
    Gate blocker, replacement, sentinel;
    std::atomic<int> old_ran{0};
    std::vector<int> delivered, sentinels;
    jobs::Pool pool(1, 1);
    pool.submit(blocker.work(), [](int) {});
    check(blocker.wait_started(), "blocker starts");
    pool.submit_replacing("pane", value_work(1, &old_ran),
                          [&](int v) { delivered.push_back(v); });
    check(pool.submit_replacing("pane", replacement.work(2),
                                [&](int v) { delivered.push_back(v); })
              .has_value(),
          "a superseded queued job hands its slot to the replacement");
    check(!pool.submit(value_work(5), [](int) {}),
          "the queue really was full");
    blocker.release();
    check(replacement.wait_started(), "the replacement takes the worker");
    // Only now is there a queue slot for the sentinel.
    auto sentinel_id = pool.submit(sentinel.work(-1),
                                   [&](int v) { sentinels.push_back(v); });
    check(sentinel_id.has_value(), "sentinel queues behind the replacement");
    replacement.release();
    check(sentinel.wait_started(), "sentinel starts");
    pool.drain();
    check(old_ran == 0 && delivered == std::vector<int>({2}),
          "only the replacement ran");
    sentinel.release();
  }
}

static void empty_key_and_resubmit_from_delivery() {
  Gate s1, s2;
  std::vector<int> delivered, sentinels;
  jobs::Pool pool(1, 8);
  check(!pool.submit_replacing("", value_work(1), [](int) {}),
        "an empty key is refused");
  bool resubmitted = false;
  pool.submit_replacing("pane", value_work(1), [&](int v) {
    delivered.push_back(v);
    resubmitted = pool.submit_replacing(
                        "pane", value_work(2),
                        [&](int w) { delivered.push_back(w); })
                      .has_value();
  });
  check(barrier(pool, s1, sentinels), "first load is in the mailbox");
  check(pool.drain() == 1, "first load delivers");
  check(resubmitted, "the key frees just before delivery, as submit_keyed");
  s1.release();
  check(barrier(pool, s2, sentinels), "second load ran");
  pool.drain();
  check(delivered == std::vector<int>({1, 2}), "both generations deliver in order");
  s2.release();
}

int main() {
  queued_supersede_never_runs();
  running_supersede_stops_and_drops();
  a_b_a_delivers_only_last_a();
  shared_key_table();
  capacity_refusal_claims_nothing();
  empty_key_and_resubmit_from_delivery();
  std::printf("%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run && checks_run > 0 ? 0 : 1;
}
