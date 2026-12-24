// Script control for the TimeOfDay singleton, under the names games
// already use:
//
//   set_time 14:30        or set_time 14.5
//   expect_time 14:30 [tolerance_hours]
//   set_timescale 4
//
// Opt-in through register_time_of_day_commands(sm), because a game with
// no clock shouldn't have these names taken. expect_time measures the
// shortest way around the clock, so 23:54 is within half an hour of
// midnight rather than a day away from it.
#pragma once

#include <cmath>
#include <format>
#include <string>
#include <string_view>

#include "../math3d.h"
#include "../time_of_day.h"
#include "pending_command.h"

namespace afterhours {
namespace testing {
namespace time_of_day_commands {

inline bool parse_hour(std::string_view text, float &out) {
  try {
    const size_t colon = text.find(':');
    if (colon == std::string_view::npos) {
      size_t used = 0;
      out = std::stof(std::string(text), &used);
      return used == text.size();
    }
    size_t used_hour = 0, used_minute = 0;
    const std::string hour_part(text.substr(0, colon));
    const std::string minute_part(text.substr(colon + 1));
    const int hour = std::stoi(hour_part, &used_hour);
    const int minute = std::stoi(minute_part, &used_minute);
    if (used_hour != hour_part.size() || used_minute != minute_part.size() ||
        minute < 0 || minute >= 60)
      return false;
    out = static_cast<float>(hour) + static_cast<float>(minute) / 60.f;
    return true;
  } catch (...) {
    return false;
  }
}

inline TimeOfDay *clock_or_fail(PendingE2ECommand &cmd) {
  TimeOfDay *clock = EntityHelper::get_singleton_cmp<TimeOfDay>();
  if (!clock)
    cmd.fail(std::format("{} needs the TimeOfDay plugin installed", cmd.name));
  return clock;
}

struct HandleSetTimeCommand : System<PendingE2ECommand> {
  void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("set_time")) return;
    float hour = 0.f;
    if (cmd.args.size() != 1 || !parse_hour(cmd.arg(0), hour)) {
      cmd.fail("set_time requires: HH:MM or decimal hours (e.g. 14:30 or 14.5)");
      return;
    }
    if (TimeOfDay *clock = clock_or_fail(cmd)) {
      clock->set_hour(hour);
      cmd.consume();
    }
  }
};

struct HandleExpectTimeCommand : System<PendingE2ECommand> {
  void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("expect_time")) return;
    float expected = 0.f;
    if (!cmd.has_args(1) || cmd.args.size() > 2 ||
        !parse_hour(cmd.arg(0), expected)) {
      cmd.fail("expect_time requires: HH:MM or decimal hours [tolerance]");
      return;
    }
    TimeOfDay *clock = clock_or_fail(cmd);
    if (!clock) return;
    const float tolerance = cmd.arg_as<float>(1, 0.5f);
    const float apart =
        std::abs(wrap(clock->hour - expected + 12.f, 0.f, 24.f) - 12.f);
    cmd.expect(apart <= tolerance,
               std::format("time is {:.2f}, expected {:.2f} (tolerance {:.2f})",
                           clock->hour, wrap(expected, 0.f, 24.f), tolerance));
  }
};

struct HandleSetTimescaleCommand : System<PendingE2ECommand> {
  void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || !cmd.is("set_timescale")) return;
    const auto scale = cmd.maybe_arg_as<float>(0);
    if (cmd.args.size() != 1 || !scale) {
      cmd.fail("set_timescale requires: multiplier");
      return;
    }
    if (TimeOfDay *clock = clock_or_fail(cmd)) {
      clock->timescale = *scale;
      cmd.consume();
    }
  }
};

inline void register_time_of_day_commands(SystemManager &sm) {
  sm.register_update_system(std::make_unique<HandleSetTimeCommand>());
  sm.register_update_system(std::make_unique<HandleExpectTimeCommand>());
  sm.register_update_system(std::make_unique<HandleSetTimescaleCommand>());
}

} // namespace time_of_day_commands
} // namespace testing
} // namespace afterhours
