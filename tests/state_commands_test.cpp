#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_SOKOL) && \
    !defined(AFTER_HOURS_USE_NONE)
#define AFTER_HOURS_USE_NONE 1
#endif
#include <afterhours/src/plugins/e2e_testing/runner.h>
#include <afterhours/src/plugins/e2e_testing/state_commands.h>

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

using namespace afterhours;
using afterhours::testing::PendingE2ECommand;
namespace sc = afterhours::testing::state_commands;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) checks_passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

static Entity dummy_entity;

static PendingE2ECommand run_expect(const std::string &name,
                                    const std::string &value) {
  PendingE2ECommand cmd;
  cmd.name = "expect_state";
  cmd.args = {name, value};
  sc::HandleExpectStateCommand{}.for_each_with(dummy_entity, cmd, 0.f);
  return cmd;
}

static PendingE2ECommand run_expect_args(std::vector<std::string> args) {
  PendingE2ECommand cmd;
  cmd.name = "expect_state";
  cmd.args = std::move(args);
  sc::HandleExpectStateCommand{}.for_each_with(dummy_entity, cmd, 0.f);
  return cmd;
}

static PendingE2ECommand run_set(const std::string &name, const std::string &value) {
  PendingE2ECommand cmd;
  cmd.name = "set_state";
  cmd.args = {name, value};
  sc::HandleSetStateCommand{}.for_each_with(dummy_entity, cmd, 0.f);
  return cmd;
}

int main() {
  sc::clear_states();
  std::string screen = "menu";
  int level = 3;
  sc::register_state("screen", [&] { return screen; },
                     [&](const std::string &v) { screen = v; });
  sc::register_state_int("level", [&] { return level; },
                         [&](int v) { level = v; });
  sc::register_state("build", [] { return std::string("42"); });

  check(run_set("screen", "gameplay").succeeded(), "set_state screen ok");
  check(screen == "gameplay", "set_state wrote screen");
  check(run_expect("screen", "gameplay").succeeded(), "expect_state screen passes");
  check(run_set("level", "7").succeeded(), "set_state level ok");
  check(level == 7, "set_state int wrote level");
  check(run_expect("level", "7").succeeded(), "expect_state int passes as decimal");

  {
    auto c = run_expect("screen", "menu");
    check(c.is_retry() && c.last_mismatch.find("gameplay") != std::string::npos,
          "expect_state mismatch retries naming actual value");
  }

  {
    auto c = run_expect("bogus_state", "x");
    check(c.is_consumed() && !c.succeeded(), "expect_state unknown fails");
    check(c.error_message.find("unknown state 'bogus_state'") != std::string::npos,
          "expect_state unknown names the state");
    check(c.error_message.find("screen") != std::string::npos,
          "expect_state unknown lists registered states");
    auto s = run_set("bogus_state", "x");
    check(!s.succeeded() && s.error_message.find("unknown state 'bogus_state'") != std::string::npos,
          "set_state unknown fails by name");
  }

  {
    check(run_expect("build", "42").succeeded(), "expect_state read-only passes");
    auto s = run_set("build", "9");
    check(!s.succeeded() && s.error_message.find("read-only") != std::string::npos,
          "set_state read-only fails by name");
  }

  {
    PendingE2ECommand c;
    c.name = "expect_state";
    c.args = {"screen"};
    sc::HandleExpectStateCommand{}.for_each_with(dummy_entity, c, 0.f);
    check(!c.succeeded() && c.error_message.find("requires") != std::string::npos,
          "expect_state without value fails with usage");
  }

  {
    const char *path = "/tmp/afterhours_state_commands_test.e2e";
    FILE *f = fopen(path, "w");
    fputs("set_state screen gameplay\nexpect_state screen gameplay\nexpect_state ball_vx >= 3\n", f);
    fclose(f);
    auto cmds = testing::parse_script(path);
    check(cmds.size() == 3, "state script parses its commands");
    if (cmds.size() == 3) {
      check(cmds[0].args.size() == 2 && cmds[0].args[0] == "screen" &&
                cmds[0].args[1] == "gameplay",
            "set_state parses name+value");
      check(cmds[1].args.size() == 2, "expect_state parses name+value");
      check(cmds[2].args == std::vector<std::string>{"ball_vx", ">=", "3"},
            "a symbolic operator survives script parsing");
    }
    remove(path);
  }

  {
    float velocity = 12.5f;
    sc::register_state_float("ball_vx", [&] { return velocity; },
                             [&](float v) { velocity = v; });
    check(run_expect_args({"ball_vx", "gt", "10"}).succeeded(), "gt passes");
    check(run_expect_args({"ball_vx", "lt", "20"}).succeeded(), "lt passes");
    check(run_expect_args({"ball_vx", "gte", "12.5"}).succeeded(),
          "gte includes the boundary");
    check(run_expect_args({"ball_vx", "lte", "12.5"}).succeeded(),
          "lte includes the boundary");
    check(run_expect_args({"level", "eq", "7.0"}).succeeded(),
          "eq compares numbers, so 7 matches 7.0");
    check(run_expect_args({"level", "ne", "8"}).succeeded(), "ne passes");
    check(run_expect_args({"ball_vx", "near", "12", "0.5"}).succeeded(),
          "near includes its tolerance");
    check(run_expect_args({"ball_vx", ">=", "12.5"}).succeeded() &&
              run_expect_args({"ball_vx", "<", "20"}).succeeded() &&
              run_expect_args({"level", "!=", "8"}).succeeded(),
          "symbolic operators mean the same thing");
    check(run_expect_args({"ball_vx", "gt", "-5"}).succeeded(),
          "negative expected values parse");

    for (const auto &args :
         std::vector<std::vector<std::string>>{{"ball_vx", "gt", "20"},
                                               {"ball_vx", "lt", "10"},
                                               {"ball_vx", "gte", "13"},
                                               {"ball_vx", "lte", "12"},
                                               {"ball_vx", "near", "12", "0.4"}}) {
      const auto c = run_expect_args(args);
      check(c.is_retry() && c.last_mismatch.find("12.5") != std::string::npos &&
                c.last_mismatch.find(args[1]) != std::string::npos,
            "failing " + args[1] + " retries quoting actual and operator");
    }
    check(run_expect_args({"ball_vx", "near", "12", "0.4"})
                  .last_mismatch.find("near 12 +/-0.4") != std::string::npos,
          "near mismatch quotes the tolerance");

    auto c = run_expect_args({"screen", "gt", "3"});
    check(c.is_retry() &&
              c.last_mismatch.find("'gameplay', which is not a number") !=
                  std::string::npos,
          "a menu name is refused as a number, never read as 0");

    for (const auto &args : std::vector<std::vector<std::string>>{
             {"ball_vx", "gt", "7abc"},
             {"ball_vx", "gt", "nan"},
             {"ball_vx", "gt", "inf"},
             {"ball_vx", "roughly", "12"},
             {"ball_vx", "near", "12"},
             {"ball_vx", "near", "12", "-1"},
             {"ball_vx", "gt", "1", "extra"}}) {
      const auto bad = run_expect_args(args);
      check(bad.is_consumed() && !bad.succeeded() && !bad.error_message.empty(),
            "malformed numeric expect fails at once: " + args[1]);
    }
    check(run_expect_args({"ball_vx", "gt", "7abc"})
                  .error_message.find("'7abc' is not a number") !=
              std::string::npos,
          "a number with a typo after it is not that number");

    check(run_expect_args({"screen", "gt"}).is_retry(),
          "two arguments still compare strings, even when one spells gt");
    check(run_set("ball_vx", "3.25").succeeded() && velocity == 3.25f,
          "set_state writes a float state");
    const auto refused = run_set("ball_vx", "fast");
    check(!refused.succeeded() && velocity == 3.25f &&
              refused.error_message.find("refused 'fast'") != std::string::npos,
          "set_state refusal fails the command instead of throwing");
    check(!run_set("level", "7abc").succeeded() && level == 7,
          "set_state int refuses a number with leftovers");
  }

  sc::clear_states();
  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) return 1;
  printf("All checks passed!\n");
  return 0;
}
