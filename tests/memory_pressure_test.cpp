// Memory pressure: the queue, the manager distribution, and the library
// caches that subscribe for themselves. simulate() is the public seam an
// app tests its own handlers with, so nothing here pressures a real
// machine; the platform source itself only gets started and stopped.

#include "ui_test_harness.h"

#include <thread>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
namespace mp = afterhours::memory_pressure;

static void tick_empty(SystemManager &sm) {
  Entities entities;
  sm.tick(entities, 0.016f);
}

TEST(events_queue_then_distribute_once_on_the_manager_thread) {
  std::vector<mp::Level> seen;
  std::thread::id handler_thread;
  const auto id = mp::subscribe([&](mp::Level level) {
    seen.push_back(level);
    handler_thread = std::this_thread::get_id();
  });
  frame_loop::reset_stats();

  // Whatever thread noticed the pressure, handlers don't run on it.
  std::thread noticer([] { mp::simulate(mp::Level::Warning); });
  const auto noticer_id = noticer.get_id();
  noticer.join();
  CHECK(seen.empty());
  CHECK(mp::pending() == 1);
  CHECK(frame_loop::frame_requested()); // an asleep on-demand app wakes

  mp::simulate(mp::Level::Warning); // a repeat decides nothing new
  CHECK(mp::pending() == 1);
  mp::simulate(mp::Level::Critical);
  mp::simulate(mp::Level::Normal);
  CHECK(mp::pending() == 3);

  std::vector<std::string> order;
  const auto order_id = mp::subscribe(
      [&](mp::Level) { order.push_back("pressure"); });
  SystemManager first, second;
  first.register_update_system(
      std::function<void(float)>{[&](float) { order.push_back("system"); }});
  tick_empty(first);
  CHECK(seen == std::vector<mp::Level>({mp::Level::Warning,
                                        mp::Level::Critical,
                                        mp::Level::Normal}));
  CHECK(handler_thread == std::this_thread::get_id());
  CHECK(handler_thread != noticer_id);
  CHECK(order.size() == 4 && order.back() == "system");
  CHECK(order[0] == "pressure"); // before any system runs

  tick_empty(second);
  tick_empty(first);
  CHECK(seen.size() == 3); // several managers, one delivery each
  CHECK(mp::pending() == 0);
  CHECK(mp::unsubscribe(id));
  CHECK(mp::unsubscribe(order_id));
  CHECK(!mp::unsubscribe(id));
}

TEST(handlers_may_change_the_list_and_simulate_again) {
  std::vector<mp::Level> seen;
  mp::SubscriptionId late = 0;
  const auto id = mp::subscribe([&](mp::Level level) {
    seen.push_back(level);
    if (level == mp::Level::Warning) {
      // Neither of these disturbs the event being delivered; the new
      // handler and the new event both belong to the next tick.
      late = mp::subscribe(
          [&](mp::Level next) { seen.push_back(next); });
      mp::simulate(mp::Level::Critical);
    }
  });
  SystemManager sm;
  mp::simulate(mp::Level::Warning);
  tick_empty(sm);
  CHECK(seen == std::vector<mp::Level>({mp::Level::Warning}));
  CHECK(mp::pending() == 1);
  tick_empty(sm);
  CHECK(seen.size() == 3); // both handlers hear the critical event
  CHECK(mp::unsubscribe(id));
  CHECK(mp::unsubscribe(late));
}

TEST(library_text_caches_purge_and_rebuild) {
  namespace wm = afterhours::ui::detail::wrap_memo;
  ui_test::ImmTestHarness h;
  auto *cache = EntityHelper::get_singleton_cmp<TextMeasureCache>();
  CHECK(cache != nullptr);
  if (!cache) return;

  cache->clear();
  measure_memo::clear();
  wm::clear();
  const auto measured = cache->measure("pressure probe", "face", 20.f);
  CHECK(measured.x > 0.f);
  CHECK(cache->size() == 1);
  const auto key = measure_memo::key_for("pressure probe", 20.f, 1.f, 7);
  measure_memo::store(key, {140.f, 20.f});
  Vector2Type out{};
  CHECK(measure_memo::lookup(key, out) && out.x == 140.f);
  const std::vector<TextSpan> runs{{"pressure probe", Color{1, 2, 3, 255}}};
  const auto wrap_key = wm::key_for(runs, 100.f, 20.f, 1.f, "Face");
  wm::store(wrap_key,
            {afterhours::ui::detail::TextRunLine{TextSpan{"pressure probe", Color{}}}});
  CHECK(wm::lookup(wrap_key) != nullptr);

  SystemManager sm;
  mp::simulate(mp::Level::Normal);
  tick_empty(sm);
  CHECK(cache->size() == 1); // relief isn't a reason to drop anything
  CHECK(measure_memo::lookup(key, out));

  mp::simulate(mp::Level::Warning);
  tick_empty(sm);
  CHECK(cache->size() == 0);
  CHECK(measure_memo::index().empty());
  CHECK(wm::index().empty());
  CHECK(!measure_memo::lookup(key, out));
  CHECK(wm::lookup(wrap_key) == nullptr);

  // Measurement still works, and the answer is the one from before.
  const auto again = cache->measure("pressure probe", "face", 20.f);
  CHECK_APPROX(again.x, measured.x);
  CHECK_APPROX(again.y, measured.y);
  CHECK(cache->size() == 1);

  // So does rendering: nothing the purge dropped was state.
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size({pixels(200), pixels(48)})
          .with_absolute_position(40, 50)
          .with_label("pressure probe")
          .with_font_size(pixels(20))
          .with_text_inset(0));
  h.render();
  CHECK(!h.drawn("text").empty());

  mp::simulate(mp::Level::Critical);
  tick_empty(sm);
  CHECK(cache->size() == 0);
}

TEST(platform_source_reports_honestly) {
  if (mp::supported()) {
    CHECK(!mp::running());
    CHECK(mp::start());
    CHECK(mp::running());
    CHECK(mp::start()); // already running is still running
    mp::stop();
    CHECK(!mp::running());
    CHECK(mp::start()); // a fresh source after a cancelled one
    mp::stop();
  } else {
    CHECK(!mp::start());
    CHECK(!mp::running());
    mp::stop();
  }
  // A real event may have queued while the source lived; it isn't this
  // test's to assert on, only to not leak into another suite.
  (void)mp::distribute();
}

int main() { return ui_test::run_registered_tests("memory pressure"); }
