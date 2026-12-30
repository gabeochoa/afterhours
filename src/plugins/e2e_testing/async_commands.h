#pragma once

#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../async_registry.h"
#include "command_registry.h"

namespace afterhours::testing::async_commands {

using Snapshot =
    std::function<std::optional<std::vector<async_registry::Status>>()>;

struct HandleAsyncCommands : CommandRegistry {
  explicit HandleAsyncCommands(Snapshot snapshot) {
    const auto handle = [snapshot = std::move(snapshot)](
                            PendingE2ECommand &cmd, float) {
      handle_async(snapshot, cmd);
    };
    on_cmd("expect_async_idle", handle);
    on_cmd("expect_async_phase", handle);
  }

private:
  static void handle_async(const Snapshot &snapshot,
                           PendingE2ECommand &cmd) {
    if (cmd.is("expect_async_phase") && !cmd.has_args(2)) {
      cmd.fail("expect_async_phase requires: <name> <phase>");
      return;
    }
    const auto statuses = snapshot ? snapshot() : std::nullopt;
    if (!statuses) {
      cmd.retry_with(std::format("{}: no async owner yet", cmd.name));
      return;
    }
    if (statuses->empty()) {
      cmd.fail(std::format("{}: no async entries are registered", cmd.name));
      return;
    }
    if (cmd.is("expect_async_idle")) {
      const std::string busy = async_registry::describe_busy(*statuses);
      cmd.expect(busy.empty(),
                 std::format("expect_async_idle: still busy: {}", busy));
      return;
    }
    for (const auto &status : *statuses) {
      if (status.name != cmd.args[0]) continue;
      cmd.expect(status.phase == cmd.args[1],
                 std::format("expect_async_phase: '{}' is '{}', expected '{}'",
                             status.name, status.phase, cmd.args[1]));
      return;
    }
    std::string known;
    for (const auto &status : *statuses) {
      if (!known.empty()) known += ", ";
      known += status.name;
    }
    cmd.fail(std::format("expect_async_phase: unknown name '{}' (registered: {})",
                         cmd.args[0], known));
  }
};

template <typename Owner, typename FindOwner>
void register_async_commands(SystemManager &sm,
                             async_registry::Registry<Owner> registry,
                             FindOwner find_owner) {
  sm.register_update_system(std::make_unique<HandleAsyncCommands>(
      Snapshot{[registry = std::move(registry),
                    find_owner = std::move(find_owner)]()
                       -> std::optional<std::vector<async_registry::Status>> {
        const Owner *owner = find_owner();
        if (!owner) return std::nullopt;
        return registry.snapshot(*owner);
      }}));
}

}
