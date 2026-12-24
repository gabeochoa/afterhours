// system_profile_test.cpp
// These assert coverage, not speed: a system the test did not write shows up,
// named, in the right phase.
//
// Before the hook a consumer could only time its own systems, so a per-draw
// regression in the library had to be found by bisect.

#define AFTERHOURS_ENABLE_PROFILING 1
#include "ui_test_harness.h"

#include <afterhours/src/plugins/e2e_testing/perf_commands.h>

#include <string>
#include <vector>

using namespace afterhours;

namespace {

struct Marker : BaseComponent {};

// Stands in for a library-provided system: the test never names it, so the
// name has to come from the default.
struct UnnamedUpdateSystem : System<Marker> {
  int seen = 0;
  void for_each_with(Entity &, Marker &, float) override { seen++; }
};

struct UnnamedRenderSystem : System<Marker> {
  void for_each_with(Entity &, Marker &, float) override {}
};

// A consumer that wants something friendlier than the type name.
struct RenamedSystem : System<Marker> {
  std::string_view name() const override { return "friendly-name"; }
  void for_each_with(Entity &, Marker &, float) override {}
};

struct Record {
  std::string name;
  SystemPhase phase;
  bool is_begin;
};

std::vector<Record> &log() {
  static std::vector<Record> v;
  return v;
}

void install_logging_hook() {
  log().clear();
  SystemManager::set_profile_hook(SystemProfileHook{
      [](std::string_view n, SystemPhase p) {
        log().push_back({std::string(n), p, true});
      },
      [](std::string_view n, SystemPhase p, int) {
        log().push_back({std::string(n), p, false});
      }});
}

void clear_hook() { SystemManager::set_profile_hook(SystemProfileHook{}); }

bool saw(const std::string &needle, SystemPhase phase) {
  for (const auto &r : log())
    if (r.name.find(needle) != std::string::npos && r.phase == phase &&
        r.is_begin)
      return true;
  return false;
}

} // namespace

std::string &captured_log() {
  static std::string s;
  return s;
}

TEST(reset_profile_command_clears_frames_and_keeps_recording) {
  using namespace afterhours::testing::perf_commands;
  using afterhours::testing::PendingE2ECommand;
  builtin_profile::reset();
  builtin_profile::enable();

  SystemManager sm;
  sm.register_update_system(std::make_unique<UnnamedUpdateSystem>());
  Entities entities;
  sm.tick(entities, 0.016f);
  profiling::default_collector().end_frame(16.0);
  CHECK(profiling::default_collector().snapshot().frames == 1);

  Entity entity;
  PendingE2ECommand command;
  command.name = "reset_profile";
  HandleResetProfileCommand{}.for_each_with(entity, command, 0.f);
  CHECK(command.is_consumed());
  CHECK(command.succeeded());
  CHECK(profiling::default_collector().snapshot().frames == 0);

  sm.tick(entities, 0.016f);
  profiling::default_collector().end_frame(16.0);
  CHECK(profiling::default_collector().snapshot().frames == 1);

  builtin_profile::disable();
}

TEST(dump_profile_json_emits_snapshot_as_json) {
  using namespace afterhours::testing::perf_commands;
  using afterhours::testing::PendingE2ECommand;
  builtin_profile::reset();
  builtin_profile::enable();

  SystemManager sm;
  sm.register_update_system(std::make_unique<UnnamedUpdateSystem>());
  Entities entities;
  sm.tick(entities, 0.016f);
  profiling::default_collector().end_frame(16.0);

  captured_log().clear();
  log_sink_fn = [](const char *, const char *message) {
    captured_log() += message;
    captured_log() += '\n';
  };

  Entity entity;
  PendingE2ECommand command;
  command.name = "dump_profile";
  command.args = {"--json"};
  HandleDumpProfileCommand{}.for_each_with(entity, command, 0.f);
  log_sink_fn = nullptr;

  CHECK(command.is_consumed());
  CHECK(command.succeeded());
  CHECK(captured_log().find("\"frames\":1") != std::string::npos);
  CHECK(captured_log().find("\"systems\"") != std::string::npos);
  CHECK(captured_log().find("UnnamedUpdateSystem") != std::string::npos);
  CHECK(captured_log().find("=== PERFORMANCE PROFILE ===") ==
        std::string::npos);

  builtin_profile::disable();
}

TEST(a_system_reports_its_own_type_name) {
  UnnamedUpdateSystem sys;
  const std::string n(sys.name());
  printf("  default name: %s\n", n.c_str());
  // Demangled, not the mangled spelling typeid hands back.
  CHECK(n.find("UnnamedUpdateSystem") != std::string::npos);
  CHECK(n.ends_with("UnnamedUpdateSystem"));
}

TEST(a_system_can_override_its_name) {
  RenamedSystem sys;
  CHECK(std::string(sys.name()) == "friendly-name");
}

TEST(the_hook_brackets_systems_in_every_phase) {
  install_logging_hook();

  SystemManager sm;
  sm.register_update_system(std::make_unique<UnnamedUpdateSystem>());
  sm.register_render_system(std::make_unique<UnnamedRenderSystem>());
  sm.register_fixed_update_system(std::make_unique<RenamedSystem>());

  Entities entities;
  sm.tick(entities, 0.016f);
  sm.fixed_tick(entities, 0.016f);
  sm.render(entities, 0.016f);

  printf("  %zu bracket events\n", log().size());
  CHECK(saw("UnnamedUpdateSystem", SystemPhase::Update));
  CHECK(saw("UnnamedRenderSystem", SystemPhase::Render));
  CHECK(saw("friendly-name", SystemPhase::FixedUpdate));

  // Every begin is matched, or a profiler built on this leaks open frames.
  int depth = 0, max_depth = 0;
  for (const auto &r : log()) {
    depth += r.is_begin ? 1 : -1;
    max_depth = std::max(max_depth, depth);
    CHECK(depth >= 0);
  }
  CHECK(depth == 0);
  CHECK(max_depth == 1); // one system at a time, never nested
  clear_hook();
}

TEST(no_hook_means_no_events) {
  clear_hook();
  log().clear();

  SystemManager sm;
  sm.register_update_system(std::make_unique<UnnamedUpdateSystem>());
  Entities entities;
  sm.tick(entities, 0.016f);

  CHECK(log().empty());
}


// The point of the hook is that dump_profile works without the consumer
// writing a profiler. puzzle wrote 518 lines of one and still saw no library
// systems; this asserts the library can now answer for itself.
TEST(the_builtin_profile_names_systems_the_consumer_never_wrote) {
  afterhours::testing::perf_commands::builtin_profile::reset();
  afterhours::testing::perf_commands::builtin_profile::enable();

  SystemManager sm;
  sm.register_update_system(std::make_unique<UnnamedUpdateSystem>());
  sm.register_render_system(std::make_unique<UnnamedRenderSystem>());

  Entities entities;
  for (int frame = 0; frame < 3; frame++) {
    sm.tick(entities, 0.016f);
    sm.render(entities, 0.016f);
    profiling::default_collector().end_frame(16.0);
  }

  auto entries = afterhours::testing::perf_commands::provider().top_entries(10);
  printf("  %zu systems timed\n", entries.size());
  CHECK(entries.size() >= 2);

  bool found_update = false, found_render = false;
  for (const auto &e : entries) {
    if (e.name.find("UnnamedUpdateSystem") != std::string::npos) {
      found_update = true;
      // Three frames, so three calls -- a profile that loses calls is worse
      // than none.
      CHECK(e.calls.value_or(0) == 3);
    }
    if (e.name.find("UnnamedRenderSystem") != std::string::npos)
      found_render = true;
  }
  CHECK(found_update);
  CHECK(found_render);

  afterhours::testing::perf_commands::builtin_profile::disable();
}


// A system is allowed to clear the hook while it is running: a UI with a
// "stop profiling" button does exactly that. The scope bracketing it must not
// then call a cleared std::function, which throws out of a destructor and
// terminates rather than failing. This crashed the profile lab on the first
// click of stop.
TEST(a_system_may_clear_the_hook_while_it_runs) {
  struct SelfDisablingSystem : System<Marker> {
    void for_each_with(Entity &, Marker &, float) override {
      SystemManager::set_profile_hook(SystemProfileHook{});
    }
  };

  install_logging_hook();
  SystemManager sm;
  sm.register_update_system(std::make_unique<SelfDisablingSystem>());

  Entities entities;
  entities.push_back(std::make_shared<Entity>());
  entities.back()->addComponent<Marker>();

  sm.tick(entities, 0.016f); // used to terminate here
  CHECK(true);
  clear_hook();
}

TEST(entities_visited_per_system) {
  for (int world = 0; world <= 5; world += 5) {
    afterhours::testing::perf_commands::builtin_profile::reset();
    afterhours::testing::perf_commands::builtin_profile::enable();

    SystemManager sm;
    sm.register_update_system(std::make_unique<UnnamedUpdateSystem>());
    Entities entities;
    for (int i = 0; i < world; ++i) {
      entities.push_back(std::make_shared<Entity>());
      entities.back()->addComponent<Marker>();
    }
    for (int frame = 0; frame < 2; frame++) {
      sm.tick(entities, 0.016f);
      profiling::default_collector().end_frame(16.0);
    }
    auto entries = afterhours::testing::perf_commands::provider().top_entries(10);
    bool found = false;
    for (const auto &e : entries) {
      if (e.name.find("UnnamedUpdateSystem") == std::string::npos) continue;
      found = true;
      printf("  world=%d visited=%d\n", world, e.entity_count.value_or(-1));
      CHECK(e.entity_count.value_or(-1) == world);
    }
    CHECK(found);
    const auto snapshot = profiling::default_collector().snapshot();
    for (const auto &s : snapshot.systems) {
      if (s.name.find("UnnamedUpdateSystem") == std::string::npos) continue;
      CHECK(s.entity_count == world);
    }
    afterhours::testing::perf_commands::builtin_profile::disable();
  }
  clear_hook();
}

TEST(dump_profile_rejects_unknown_flags) {
  using namespace afterhours::testing::perf_commands;
  using afterhours::testing::PendingE2ECommand;
  Entity entity;
  PendingE2ECommand command;
  command.name = "dump_profile";
  command.args = {"--yaml"};
  HandleDumpProfileCommand{}.for_each_with(entity, command, 0.f);
  CHECK(command.is_consumed());
  CHECK(!command.succeeded());
}

TEST(dump_profile_text_fails_when_no_frame_was_ever_closed) {
  using namespace afterhours::testing::perf_commands;
  using afterhours::testing::PendingE2ECommand;
  provider() = PerfProvider{};
  builtin_profile::reset();
  builtin_profile::enable();

  SystemManager sm;
  sm.register_update_system(std::make_unique<UnnamedUpdateSystem>());
  Entities entities;
  sm.tick(entities, 0.016f);
  // Timed work exists; no frame was ever closed over it.
  CHECK(profiling::default_collector().snapshot().frames == 0);

  Entity entity;
  PendingE2ECommand command;
  command.name = "dump_profile";
  HandleDumpProfileCommand{}.for_each_with(entity, command, 0.f);
  CHECK(command.is_consumed());
  CHECK(!command.succeeded());
  CHECK(command.error_message.find("end_frame") != std::string::npos);

  profiling::default_collector().end_frame(16.0);
  PendingE2ECommand after;
  after.name = "dump_profile";
  HandleDumpProfileCommand{}.for_each_with(entity, after, 0.f);
  CHECK(after.succeeded());
  builtin_profile::disable();

  // A custom provider has no frame notion unless it offers one, so it
  // still dumps exactly as it did before.
  PerfProvider custom;
  custom.top_entries = [](int) {
    return std::vector<PerfEntry>{{"game-system", 1.5f, std::nullopt,
                                   std::nullopt}};
  };
  provider() = custom;
  PendingE2ECommand custom_command;
  custom_command.name = "dump_profile";
  HandleDumpProfileCommand{}.for_each_with(entity, custom_command, 0.f);
  CHECK(custom_command.succeeded());

  // ...and one that does offer a count gets the same refusal at zero.
  custom.frames_recorded = []() -> std::uint64_t { return 0; };
  provider() = custom;
  PendingE2ECommand empty_custom;
  empty_custom.name = "dump_profile";
  HandleDumpProfileCommand{}.for_each_with(entity, empty_custom, 0.f);
  CHECK(!empty_custom.succeeded());
  provider() = PerfProvider{};
}

int main() { return ui_test::run_registered_tests("system profile"); }
