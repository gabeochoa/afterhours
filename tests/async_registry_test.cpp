#define AFTER_HOURS_USE_NONE 1
#define FMT_HEADER_ONLY
#include <afterhours/src/plugins/e2e_testing/async_commands.h>
#include <afterhours/src/plugins/e2e_testing/runner.h>

#include <cassert>
#include <string>

using namespace afterhours;

struct Repo {
  bool refreshing = true;
  bool blame_ready = false;
  bool semantic_busy = true;
};

static Entity dummy;

int main() {
  using Entry = async_registry::Entry<Repo>;
  async_registry::Registry<Repo> registry{{
      Entry{"refresh", [](const Repo &r) { return r.refreshing; },
            [](const Repo &r) { return r.refreshing ? "Running" : "Idle"; }, true},
      Entry{"blame", [](const Repo &r) { return !r.blame_ready; },
            [](const Repo &r) { return r.blame_ready ? "Ready" : "Pending"; }, true},
      // Not gating: a language server that's still warming up shouldn't hold
      // every screenshot hostage.
      Entry{"semantic", [](const Repo &r) { return r.semantic_busy; },
            [](const Repo &) { return "Busy"; }, false},
  }};
  assert(registry.problems().empty());
  Repo repo;
  assert(!registry.idle(repo));
  assert(async_registry::describe_busy(registry.snapshot(repo)) ==
         "refresh (Running), blame (Pending)");
  assert(registry.phase(repo, "blame") == "Pending");
  assert(!registry.phase(repo, "nope"));

  Repo *owner = &repo;
  testing::async_commands::HandleAsyncCommands handler{
      testing::async_commands::Snapshot{[&]() -> std::optional<
                                             std::vector<async_registry::Status>> {
        if (!owner) return std::nullopt;
        return registry.snapshot(*owner);
      }}};
  const auto run = [&](std::string name, std::vector<std::string> args = {}) {
    testing::PendingE2ECommand cmd;
    cmd.name = std::move(name);
    cmd.args = std::move(args);
    handler.for_each_with(dummy, cmd, 0.f);
    return cmd;
  };

  auto waiting = run("expect_async_idle");
  assert(waiting.is_retry());
  assert(waiting.last_mismatch ==
         "expect_async_idle: still busy: refresh (Running), blame (Pending)");

  // The real cleanup system, spending a wait_until budget that runs out: the
  // failure names the work instead of reporting a bare timeout.
  testing::PendingE2ECommand timed;
  timed.name = "expect_async_idle";
  timed.wait_until_seconds = 2.f;
  timed.retry_budget = 2.f;
  handler.for_each_with(dummy, timed, 0.f);
  testing::E2ECommandCleanupSystem cleanup;
  cleanup.for_each_with(dummy, timed, 1.f);
  assert(!timed.is_consumed());
  handler.for_each_with(dummy, timed, 0.f);
  cleanup.for_each_with(dummy, timed, 1.5f);
  assert(timed.is_consumed() && !timed.succeeded());
  assert(timed.error_message.find("still busy: refresh (Running), blame (Pending)") !=
         std::string::npos);

  repo.refreshing = false;
  assert(run("expect_async_idle").last_mismatch ==
         "expect_async_idle: still busy: blame (Pending)");
  repo.blame_ready = true;
  assert(registry.idle(repo));
  assert(run("expect_async_idle").succeeded());
  assert(run("expect_async_phase", {"blame", "Ready"}).succeeded());
  const auto wrong = run("expect_async_phase", {"blame", "Pending"});
  assert(wrong.is_retry() && wrong.last_mismatch.find("'Ready'") != std::string::npos);
  const auto unknown = run("expect_async_phase", {"bogus", "Idle"});
  assert(unknown.is_consumed() && !unknown.succeeded());
  assert(unknown.error_message.find("refresh, blame, semantic") != std::string::npos);
  assert(!run("expect_async_phase", {"blame"}).succeeded());

  owner = nullptr;
  const auto missing = run("expect_async_idle");
  assert(missing.is_retry() &&
         missing.last_mismatch.find("no async owner yet") != std::string::npos);

  testing::async_commands::HandleAsyncCommands empty{
      testing::async_commands::Snapshot{[] { return std::vector<async_registry::Status>{}; }}};
  testing::PendingE2ECommand cmd;
  cmd.name = "expect_async_idle";
  empty.for_each_with(dummy, cmd, 0.f);
  assert(!cmd.succeeded() &&
         cmd.error_message.find("no async entries") != std::string::npos);

  async_registry::Registry<Repo> broken{{
      Entry{"refresh", nullptr, nullptr, true},
      Entry{"refresh", [](const Repo &) { return false; }, nullptr, false},
      Entry{"", [](const Repo &) { return false; }, nullptr, false},
  }};
  const auto problems = broken.problems();
  assert(problems.size() == 3);
  assert(!async_registry::Registry<Repo>{{}}.problems().empty());
  assert(broken.idle(repo));

  SystemManager systems;
  owner = &repo;
  testing::async_commands::register_async_commands(
      systems, registry, [&] { return static_cast<const Repo *>(owner); });
  return 0;
}
