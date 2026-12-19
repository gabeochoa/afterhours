// One line in a script that says the shaders this run loaded are the
// shaders it asked for.
//
//   expect_no_shader_failures          every shader loaded so far
//   expect_no_shader_failures water    just that one
//   clear_shader_failures              start a fresh window
//
// Raylib covers a link failure or a missing file with its default program,
// so a screenshot can look plausible while a shader never ran. The loaders
// record those loads in graphics::shader_failures() (see shader_failures.h)
// and this reads them back. It's registered with the builtin handlers rather
// than sitting behind an opt-in, because the collector needs no backend and
// a game shouldn't have to wire anything up to ask the question.
//
// Put the assertion after whatever loads the shaders. Startup loads count,
// since nothing clears the collector at a script boundary.
#pragma once

#include <string>

#include "../../logging.h"
#include "../../shader_failures.h"
#include "pending_command.h"

namespace afterhours {
namespace testing {
namespace shader_commands {

struct HandleExpectNoShaderFailuresCommand : System<PendingE2ECommand> {
  void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("expect_no_shader_failures"))
      return;
    if (cmd.args.size() > 1) {
      cmd.fail("expect_no_shader_failures requires: [shader-name]");
      return;
    }
    const std::string only = cmd.args.empty() ? "" : cmd.arg(0);
    if (!only.empty() && !graphics::shader_load_attempted(only)) {
      cmd.fail("expect_no_shader_failures: '" + only +
               "' was never loaded this run, so it can't pass");
      return;
    }
    std::string report;
    int matched = 0;
    for (const auto &failure : graphics::shader_failures()) {
      if (!only.empty() && failure.name != only)
        continue;
      matched++;
      report += "\n  " + graphics::describe_shader_failure(failure);
    }
    if (matched == 0) {
      log_info("expect_no_shader_failures: {} (PASS)",
               only.empty() ? std::string("no shader failed this run")
                            : "'" + only + "' loaded");
      cmd.consume();
      return;
    }
    // No retry here, unlike the assertions that wait for a state to land. A
    // recorded failure can't un-happen on a later frame, so waiting would
    // only turn a clear answer into a timeout.
    cmd.fail("expect_no_shader_failures: " + std::to_string(matched) +
             (matched == 1 ? " shader didn't load as requested:"
                           : " shaders didn't load as requested:") +
             report);
  }
};

struct HandleClearShaderFailuresCommand : System<PendingE2ECommand> {
  void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("clear_shader_failures"))
      return;
    if (!cmd.args.empty()) {
      cmd.fail("clear_shader_failures takes no arguments");
      return;
    }
    graphics::clear_shader_failures();
    cmd.consume();
  }
};

inline void register_shader_commands(SystemManager &sm) {
  sm.register_update_system(
      std::make_unique<HandleExpectNoShaderFailuresCommand>());
  sm.register_update_system(
      std::make_unique<HandleClearShaderFailuresCommand>());
}

} // namespace shader_commands
} // namespace testing
} // namespace afterhours
