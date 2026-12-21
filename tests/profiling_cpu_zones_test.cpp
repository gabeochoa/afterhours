// A clock a gate can use, and zones where the library's own work is.
//
// The clock case is a sleep: wall time has to see it and thread CPU
// must not, in the same frame and the same zone, or one of the two
// collectors is lying about which clock it is. The zone case runs a
// real UI frame -- layout, text, hit resolution, both renderers --
// because a zone no library code reaches is a name in a header.
#define AFTERHOURS_ENABLE_PROFILING 1
#include "ui_test_harness.h"
#include <afterhours/src/plugins/e2e_testing/perf_commands.h>
#include <afterhours/src/plugins/profiling.h>

#include <thread>

using namespace afterhours;

namespace {

profiling::Collector collector_in(profiling::ClockKind clock) {
  profiling::Options options;
  options.sample_process = false;
  options.clock = clock;
  return profiling::Collector(options);
}

const profiling::SystemSample *row(const profiling::Snapshot &snapshot,
                                   const char *name) {
  for (const auto &sample : snapshot.systems)
    if (sample.name == name) return &sample;
  return nullptr;
}

void burn() {
  volatile double total = 0;
  for (int i = 0; i < 4000000; ++i) total += i * 0.5;
  (void)total;
}

} // namespace

TEST(a_sleep_costs_wall_time_and_no_thread_cpu) {
  if (!profiling::thread_cpu_seconds()) return; // no such clock here
  auto wall = collector_in(profiling::ClockKind::Wall);
  auto cpu = collector_in(profiling::ClockKind::ThreadCpu);
  CHECK(wall.start());
  CHECK(cpu.start());
  {
    AFTERHOURS_PROFILE_ZONE("sleeping");
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
  }
  {
    AFTERHOURS_PROFILE_ZONE("burning");
    burn();
  }
  wall.end_frame();
  cpu.end_frame();
  const auto wall_snapshot = wall.snapshot();
  const auto cpu_snapshot = cpu.snapshot();
  CHECK(wall_snapshot.clock == profiling::ClockKind::Wall);
  CHECK(cpu_snapshot.clock == profiling::ClockKind::ThreadCpu);
  const auto *wall_sleep = row(wall_snapshot, "sleeping");
  const auto *cpu_sleep = row(cpu_snapshot, "sleeping");
  const auto *cpu_burn = row(cpu_snapshot, "burning");
  CHECK(wall_sleep && cpu_sleep && cpu_burn);
  if (!wall_sleep || !cpu_sleep || !cpu_burn) return;
  CHECK(wall_sleep->total_ms >= 30);
  // Descheduled is not work. Generous, because a loaded box still
  // grants the wakeup, and nowhere near the sleep.
  CHECK(cpu_sleep->total_ms < 10);
  CHECK(cpu_burn->total_ms > 0);
  CHECK(wall_snapshot.frame_ms.front() >= 30);
  CHECK(cpu_snapshot.frame_ms.front() < wall_snapshot.frame_ms.front());
  const std::string json =
      testing::perf_commands::snapshot_json(cpu_snapshot);
  CHECK(json.find("\"clock\":\"thread_cpu\"") != std::string::npos);
  CHECK(json.find("\"mean_self_ms\"") != std::string::npos);
}

TEST(self_time_is_what_is_left_after_the_children) {
  auto collector = collector_in(profiling::ClockKind::Wall);
  CHECK(collector.start());
  {
    AFTERHOURS_PROFILE_ZONE("outer");
    std::this_thread::sleep_for(std::chrono::milliseconds(4));
    {
      AFTERHOURS_PROFILE_ZONE("inner");
      std::this_thread::sleep_for(std::chrono::milliseconds(12));
      { AFTERHOURS_PROFILE_ZONE("leaf"); }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(4));
  }
  collector.end_frame(16);
  const auto snapshot = collector.snapshot(true);
  const auto *outer = row(snapshot, "outer");
  const auto *inner = row(snapshot, "inner");
  const auto *leaf = row(snapshot, "leaf");
  CHECK(outer && inner && leaf);
  if (!outer || !inner || !leaf) return;
  CHECK(outer->parent.empty() && outer->depth == 0);
  CHECK(inner->parent == "outer" && inner->depth == 1);
  CHECK(leaf->parent == "inner" && leaf->depth == 2);
  CHECK(inner->total_ms >= 10);
  CHECK(outer->self_total_ms < outer->total_ms - 5);
  CHECK(outer->self_total_ms > 0);
  CHECK(outer->frame_self_history.size() == 1);
  // Summing self is the frame's scoped work; summing total would
  // count the inner sleep three times.
  double self = 0;
  for (const auto &sample : snapshot.systems) self += sample.self_total_ms;
  CHECK(self <= outer->total_ms + 1);
  const std::string collapsed = profiling::snapshot_to_collapsed(snapshot);
  CHECK(collapsed.find("frame;Update;outer;inner ") != std::string::npos);
  CHECK(collapsed.find("frame;Update;inner;leaf ") != std::string::npos);
}

TEST(the_library_places_zones_inside_a_real_frame) {
  for (bool batched : {false, true}) {
    ui_test::ImmTestHarness h;
    auto collector = collector_in(profiling::thread_cpu_seconds()
                                      ? profiling::ClockKind::ThreadCpu
                                      : profiling::ClockKind::Wall);
    CHECK(collector.start());
    SystemManager manager;
    manager.register_update_system([&](float) {
      h.begin_frame();
      for (int i = 0; i < 24; ++i)
        ui::imm::div(
            h.context(), ui::imm::mk(h.root(), i),
            ui::imm::ComponentConfig{}
                .with_size({ui::pixels(200), ui::Size{ui::Dim::Text, 0.f, 1.f}})
                .with_absolute_position((i % 4) * 210.f, (i / 4) * 70.f)
                .with_label("the quick brown fox jumps over the lazy dog "
                            "again and again")
                .with_word_wrap(true)
                .with_font_size(20.f)
                .with_debug_name("paragraph"));
      h.layout_only();
      ui::ResolveHitTarget<ui_test::TestInputAction> hit;
      hit.context = &h.context();
      hit.resolve();
    });
    manager.register_render_system([&](float) {
      if (batched)
        h.render_batched();
      else
        h.render();
    });
    Entities entities;
    manager.tick(entities, 1.f / 60.f);
    manager.render(entities, 1.f / 60.f);
    collector.end_frame();
    const auto snapshot = collector.snapshot();
    for (const char *name :
         {"ui.layout", "ui.layout.prepare", "ui.layout.standalone",
          "ui.layout.parents", "ui.layout.children", "ui.layout.violations",
          "ui.layout.relative", "ui.layout.bounds", "ui.text_wrap",
          "ui.hit_resolution", "ui.render_command_build", "ui.render_draw"}) {
      const auto *sample = row(snapshot, name);
      CHECK(sample != nullptr);
      if (sample) CHECK(sample->calls >= 1);
    }
    const auto *layout = row(snapshot, "ui.layout");
    const auto *standalone = row(snapshot, "ui.layout.standalone");
    const auto *draw = row(snapshot, "ui.render_draw");
    CHECK(layout && standalone && draw);
    if (layout && standalone && draw) {
      CHECK(standalone->parent == "ui.layout");
      CHECK(standalone->depth == layout->depth + 1);
      CHECK(draw->phase == SystemPhase::Render);
      CHECK(!draw->parent.empty()); // the render system that opened it
    }
    collector.stop();
  }
}

TEST(a_text_measure_zone_is_a_cache_miss) {
  ui_test::ImmTestHarness h;
  auto *cache = EntityHelper::get_singleton_cmp<ui::TextMeasureCache>();
  CHECK(cache != nullptr);
  if (!cache) return;
  auto collector = collector_in(profiling::ClockKind::Wall);
  CHECK(collector.start());
  const std::string text =
      "a string no other test measures " +
      std::to_string(
          std::chrono::steady_clock::now().time_since_epoch().count());
  for (int i = 0; i < 5; ++i) (void)cache->measure(text, "default", 20.f);
  collector.end_frame(16);
  const auto snapshot = collector.snapshot();
  const auto *measure = row(snapshot, "ui.text_measure");
  CHECK(measure != nullptr);
  if (measure) CHECK(measure->calls == 1);
}

int main() { return ui_test::run_registered_tests("profiling CPU zones"); }
