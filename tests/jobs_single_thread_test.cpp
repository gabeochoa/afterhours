// The arm only a COOP/COEP-free browser would otherwise reach.
#define AFTERHOURS_JOBS_SINGLE_THREAD 1
#include <afterhours/src/plugins/jobs.h>

#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

using namespace afterhours;
static int run_count = 0, passed = 0;
static void check(bool c, const std::string &what) {
  ++run_count;
  if (c) ++passed;
  else std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

int main() {
  static_assert(!jobs::threads_available);
  const auto main_thread = std::this_thread::get_id();
  bool ran_on_main = false;
  auto future = jobs::async([&] {
    ran_on_main = std::this_thread::get_id() == main_thread;
    return 42;
  });
  check(future.get() == 42 && ran_on_main,
        "deferred async runs on the caller at get(), no deadlock");

  jobs::Pool pool(4, 16);
  check(pool.deferred(), "a four-thread wish becomes a deferred pool");
  std::vector<std::string> order;
  auto submit = [&](const char *name, jobs::Priority p) {
    return pool.submit(
        [name, main_thread](std::stop_token) {
          return std::string(name) +
                 (std::this_thread::get_id() == main_thread ? "" : "-off");
        },
        [&](std::string value) { order.push_back(value); }, p);
  };
  check(submit("background", jobs::Priority::Background).has_value(), "queues");
  check(submit("foreground", jobs::Priority::Foreground).has_value(), "queues");
  check(order.empty() && pool.queued() == 2, "nothing runs at submit");
  check(pool.drain() == 2, "plain drain still delivers everything");
  check(order == std::vector<std::string>{"foreground", "background"},
        "foreground first, on this thread");

  // Budget: one slow job always runs, the rest wait for another frame.
  int ran = 0;
  for (int i = 0; i < 3; ++i)
    pool.submit(
        [&](std::stop_token) {
          std::this_thread::sleep_for(std::chrono::milliseconds(5));
          return ++ran;
        },
        [](int) {});
  check(pool.pump(1.0) == 1, "a 1ms budget runs one 5ms job, not three");
  check(pool.queued() == 2, "the rest stay queued");
  check(pool.drain() == 3, "and an unbudgeted drain finishes them");

  auto cancelled = submit("never", jobs::Priority::Foreground);
  pool.cancel(*cancelled);
  check(pool.drain() == 0 && order.size() == 2, "cancel works in the queue");

  jobs::Pool small(2, 1);
  check(small.submit([](std::stop_token) { return 1; }, [](int) {}).has_value(),
        "capacity one takes one");
  check(!small.submit([](std::stop_token) { return 2; }, [](int) {}),
        "and refuses the next, same as threaded");
  small.shutdown();
  check(small.drain() == 0, "shutdown drops queued work");

  std::printf("jobs_single_thread_test: %d/%d\n", passed, run_count);
  return passed == run_count ? 0 : 1;
}
