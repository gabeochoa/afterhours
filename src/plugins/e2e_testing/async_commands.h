#pragma once

#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../async_registry.h"
#include "pending_command.h"

namespace afterhours::testing::async_commands {

using Snapshot =
    std::function<std::optional<std::vector<async_registry::Status>>()>;

struct HandleAsyncCommands : System<PendingE2ECommand> {
  Snapshot snapshot;
  explicit HandleAsyncCommands(Snapshot snapshot)
      : snapshot(std::move(snapshot)) {}

  void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() ||
        (!cmd.is("expect_async_idle") && !cmd.is("expect_async_phase")))
      return;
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

inline void register_async_commands(SystemManager &sm, Snapshot snapshot) {
  sm.register_update_system(
      std::make_unique<HandleAsyncCommands>(std::move(snapshot)));
}

template <typename Owner, typename FindOwner>
void register_async_commands(SystemManager &sm,
                             async_registry::Registry<Owner> registry,
                             FindOwner find_owner) {
  register_async_commands(
      sm, Snapshot{[registry = std::move(registry),
                    find_owner = std::move(find_owner)]()
                       -> std::optional<std::vector<async_registry::Status>> {
        const Owner *owner = find_owner();
        if (!owner) return std::nullopt;
        return registry.snapshot(*owner);
      }});
}

} // namespace afterhours::testing::async_commands
