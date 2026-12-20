#include <afterhours/src/plugins/jobs.h>
#include <afterhours/src/plugins/path_glob.h>
#include <atomic>
#include <chrono>
#include <thread>
#include <cstdio>
static int checks_run = 0, checks_passed = 0;
static void check_(bool c, const char *e, int l) {
  checks_run++;
  if (c) checks_passed++;
  else std::fprintf(stderr, "  FAIL: %s (line %d)\n", e, l);
}
#define CHECK(e) check_(static_cast<bool>(e), #e, __LINE__)

using namespace afterhours;
static bool eventually(auto pred) {
  auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
  while (!pred()) { if (std::chrono::steady_clock::now() > end) return false; std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
  return true;
}
int main() {
  CHECK(path_glob_matches("src/**/*.h", "src/a/b.h"));
  CHECK(path_glob_matches("src/**/*.h", "src/b.h")); // ** takes no directory too
  CHECK(!path_glob_matches("src/*.h", "src/a/b.h"));
  CHECK(path_glob_matches("*.h", ".hidden.h"));
  CHECK(path_glob_matches("a?c", "abc")); CHECK(!path_glob_matches("a?c", "ac"));
  CHECK(path_glob_matches("[abc].txt", "b.txt"));
  CHECK(path_glob_matches("[a-z].txt", "q.txt"));
  CHECK(!path_glob_matches("[a-z].txt", "Q.txt")); // case-sensitive
  CHECK(path_glob_matches("[!a-z].txt", "Q.txt"));
  CHECK(path_glob_matches("[]a].txt", "].txt"));
  CHECK(path_glob_matches("[abc", "[abc")); // malformed class is literal
  CHECK(path_glob_matches("**", "a/b/c")); CHECK(path_glob_matches("", ""));
  CHECK(!path_glob_matches("", "a")); CHECK(!path_glob_matches("a/", "a"));
  CHECK(path_glob_matches("a/**/b/**/c", "a/x/y/b/c"));
  CHECK(!path_glob_matches("a/**/b", "a/x/c"));
  CHECK(path_glob_matches("src/*_test.cpp", "src/jobs_test.cpp"));

  jobs::Pool pool(1, 4);
  std::atomic<bool> release{false}; std::atomic<int> ran{0};
  int delivered = 0, last = 0;
  auto blocking = [&](int v){ return [&,v](std::stop_token){ ran++; while(!release) std::this_thread::sleep_for(std::chrono::milliseconds(1)); return v; }; };
  auto deliver = [&](int v){ delivered++; last = v; };
  auto first = pool.submit_keyed("thumb:1", blocking(1), deliver);
  CHECK(first.has_value()); CHECK(pool.has_key("thumb:1"));
  CHECK(eventually([&]{ return ran == 1; }));
  // Duplicate while running: same id, its work never runs
  CHECK(pool.submit_keyed("thumb:1", blocking(2), deliver) == first);
  auto queued = pool.submit_keyed("thumb:2", blocking(3), deliver);
  CHECK(queued && queued != first);
  CHECK(pool.submit_keyed("thumb:2", blocking(4), deliver) == queued); // while queued
  CHECK(!pool.submit_keyed("", blocking(9), deliver).has_value());
  release = true;
  CHECK(eventually([&]{ return ran == 2; }));
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  CHECK(pool.submit_keyed("thumb:1", blocking(5), deliver) == first); // still in mailbox
  CHECK(pool.drain() == 2); CHECK(delivered == 2); CHECK(last == 3);
  CHECK(!pool.has_key("thumb:1"));
  // Key free after delivery; delivery may resubmit its own key
  bool resubmitted = false;
  auto again = pool.submit_keyed("thumb:1", [](std::stop_token){ return 7; },
    [&](int v){ last = v; resubmitted = pool.submit_keyed("thumb:1", [](std::stop_token){ return 8; }, [&](int w){ last = w; }).has_value(); });
  CHECK(again && again != first);
  CHECK(eventually([&]{ return pool.drain() > 0; }));
  CHECK(resubmitted && last == 7);
  CHECK(eventually([&]{ return pool.drain() > 0; })); CHECK(last == 8);
  // Cancel frees the key even for a queued job
  release = false;
  pool.submit_keyed("block", blocking(1), deliver);
  CHECK(eventually([&]{ return ran == 3; }));
  auto victim = pool.submit_keyed("victim", blocking(2), deliver);
  pool.cancel(*victim);
  CHECK(!pool.has_key("victim"));
  CHECK(pool.submit_keyed("victim", [](std::stop_token){ return 3; }, deliver) != victim);
  release = true;
  CHECK(eventually([&]{ pool.drain(); return last == 3; }));
  // Capacity refusal claims nothing (1 slot, blocked worker + 1 queued)
  jobs::Pool small(1, 1); release = false; ran = 0;
  small.submit_keyed("a", blocking(1), deliver);
  CHECK(eventually([&]{ return ran == 1; }));
  small.submit_keyed("b", blocking(2), deliver);
  CHECK(!small.submit_keyed("c", blocking(3), deliver).has_value());
  CHECK(!small.has_key("c"));
  release = true;
  std::printf("%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run && checks_run > 0 ? 0 : 1;
}
