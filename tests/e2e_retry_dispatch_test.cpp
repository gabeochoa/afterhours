// Dispatch-level companion to e2e_retry_test.cpp (which covers the
// retrying-assert helper state machine directly): these drive a real
// SystemManager across frames, proving a retried command is re-evaluated
// (not consumed early by later handlers) and that a never-matching command
// times out with its latest mismatch.
#define AFTER_HOURS_ENABLE_E2E_TESTING
#include "ui_test_harness.h"
#include <afterhours/src/plugins/e2e_testing/e2e_testing.h>

#include <memory>

using namespace afterhours;
using namespace afterhours::testing;

// Asks for another frame twice, then succeeds: proves a retried command is
// re-evaluated (not consumed early) and finishes cleanly.
struct FlakyReady : System<PendingE2ECommand> {
  int evaluations = 0;
  void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("become_ready")) return;
    evaluations++;
    if (evaluations < 3) {
      cmd.retry_with("not ready yet");
      return;
    }
    cmd.consume();
  }
};

// Never succeeds: proves the timeout fires and reports the latest mismatch
// from retry_with, not a generic message.
struct NeverReady : System<PendingE2ECommand> {
  void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("become_ready")) return;
    cmd.retry_with("still not ready");
  }
};

struct States {
  EntityCollection collection;
  SystemManager pack;

  States() {
    EntityHelper::set_default_collection(&collection);
    reset_command_error_count();
  }
  // Custom handlers must be registered before the unknown handler and
  // cleanup: the unknown handler fails anything still unconsumed.
  void finish_setup() {
    register_unknown_handler(pack);
    register_cleanup(pack);
  }
  ~States() { EntityHelper::set_default_collection(nullptr); }

  PendingE2ECommand &send(const std::string &name) {
    auto &cmd = collection.createEntity().addComponent<PendingE2ECommand>();
    cmd.name = name;
    collection.merge_entity_arrays();
    return cmd;
  }
};

TEST(retry_then_success_consumes_on_the_third_frame) {
  States s;
  auto worker = std::make_unique<FlakyReady>();
  FlakyReady *w = worker.get();
  s.pack.register_update_system(std::move(worker));
  s.finish_setup();
  s.send("become_ready");
  for (int i = 0; i < 5; ++i) s.pack.run(1.f / 60.f);
  CHECK(get_command_error_count() == 0);
  CHECK(w->evaluations == 3);
  CHECK(s.collection.get_entities().empty());
}

TEST(retry_forever_times_out_with_the_latest_mismatch) {
  static std::string captured;
  captured.clear();
  const auto previous = log_sink_fn;
  log_sink_fn = [](const char *, const char *message) { captured += message; };
  States s;
  auto worker = std::make_unique<NeverReady>();
  s.pack.register_update_system(std::move(worker));
  s.finish_setup();
  s.send("become_ready");
  for (int i = 0; i <= PendingE2ECommand::MAX_FRAMES + 1; ++i)
    s.pack.run(1.f / 60.f);
  log_sink_fn = previous;
  CHECK(get_command_error_count() == 1);
  CHECK(captured.find("still not ready") != std::string::npos);
}

int main() { return ui_test::run_registered_tests("E2E retry"); }
