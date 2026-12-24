#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_SOKOL) && \
    !defined(AFTER_HOURS_USE_NONE)
#define AFTER_HOURS_USE_NONE 1
#endif
#include <afterhours/src/plugins/e2e_testing/state_commands.h>

#include <cstdio>
#include <string>
#include <vector>

using namespace afterhours;
using afterhours::testing::PendingE2ECommand;
namespace sc = afterhours::testing::state_commands;

static int run_count = 0, passed = 0;
static void check(bool cond, const std::string &what) {
  ++run_count;
  if (cond) ++passed;
  else std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

static Entity dummy;
static PendingE2ECommand run(const std::string &name,
                             std::vector<std::string> args) {
  PendingE2ECommand cmd;
  cmd.name = name;
  cmd.args = std::move(args);
  sc::HandleExpectFlagCommand{}.for_each_with(dummy, cmd, 0.f);
  return cmd;
}

int main() {
  sc::clear_states();
  bool light = false;
  int reads = 0;
  sc::register_expect_flag("expect_light", [&] { ++reads; return light; });
  sc::register_expect_flag("expect_map_open", [] { return true; });

  check(run("expect_light", {"off"}).succeeded(), "off passes when off");
  check(run("expect_map_open", {"on"}).succeeded(), "second flag is its own");
  {
    auto c = run("expect_light", {"on"});
    check(c.is_retry(), "mismatch retries instead of failing");
    check(c.last_mismatch == "expect_light: is off, expected on",
          "mismatch names both sides: " + c.last_mismatch);
    // The runner rearms a retry each frame; the same command must pass
    // once the world changes, without re-registering anything.
    light = true;
    c.state = testing::CommandState::Ready;
    sc::HandleExpectFlagCommand{}.for_each_with(dummy, c, 0.f);
    check(c.succeeded(), "retried command passes after the flag flips");
  }
  check(reads >= 3, "getter is read per evaluation, not cached");
  {
    auto c = run("expect_light", {"yes"});
    check(c.is_consumed() && !c.succeeded(), "yes is not on|off");
    check(c.error_message.find("expected on|off, got 'yes'") !=
              std::string::npos,
          "bad argument says what it wanted");
  }
  check(!run("expect_light", {}).succeeded(), "missing argument fails");
  {
    auto c = run("expect_something_else", {"on"});
    check(!c.is_consumed() && !c.is_retry(),
          "unregistered name is left for other handlers");
  }
  // Re-registering replaces the getter, the way register_state does.
  sc::register_expect_flag("expect_light", [] { return false; });
  check(run("expect_light", {"off"}).succeeded(), "re-register replaces");
  sc::clear_states();
  check(!run("expect_light", {"off"}).is_consumed(),
        "clear_states drops flags into the old world");

  std::printf("expect_flag_test: %d/%d\n", passed, run_count);
  return passed == run_count ? 0 : 1;
}
