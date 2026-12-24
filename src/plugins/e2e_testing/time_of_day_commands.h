// Opt-in set_time / expect_time / set_timescale for the TimeOfDay singleton.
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

struct HandleTimeOfDayCommands : System<PendingE2ECommand> {
  void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed() || (cmd.name != "set_time" &&
                              cmd.name != "expect_time" &&
                              cmd.name != "set_timescale"))
      return;
    float hour = 0.f;
    const auto scale = cmd.maybe_arg_as<float>(0);
    if (cmd.is("set_time") &&
        (cmd.args.size() != 1 || !parse_hour(cmd.arg(0), hour))) {
      cmd.fail("set_time requires: HH:MM or decimal hours (e.g. 14:30 or 14.5)");
      return;
    }
    if (cmd.is("expect_time") && (!cmd.has_args(1) || cmd.args.size() > 2 ||
                                  !parse_hour(cmd.arg(0), hour))) {
      cmd.fail("expect_time requires: HH:MM or decimal hours [tolerance]");
      return;
    }
    if (cmd.is("set_timescale") && (cmd.args.size() != 1 || !scale)) {
      cmd.fail("set_timescale requires: multiplier");
      return;
    }
    TimeOfDay *clock = EntityHelper::get_singleton_cmp<TimeOfDay>();
    if (!clock) {
      cmd.fail(std::format("{} needs the TimeOfDay plugin installed", cmd.name));
      return;
    }
    if (cmd.is("expect_time")) {
      const float tolerance = cmd.arg_as<float>(1, 0.5f);
      // Shortest way around midnight.
      const float apart =
          std::abs(wrap(clock->hour - hour + 12.f, 0.f, 24.f) - 12.f);
      cmd.expect(apart <= tolerance,
                 std::format("time is {:.2f}, expected {:.2f} (tolerance {:.2f})",
                             clock->hour, wrap(hour, 0.f, 24.f), tolerance));
      return;
    }
    if (cmd.is("set_time")) clock->set_hour(hour);
    else clock->timescale = *scale;
    cmd.consume();
  }
};

inline void register_time_of_day_commands(SystemManager &sm) {
  sm.register_update_system(std::make_unique<HandleTimeOfDayCommands>());
}

} // namespace time_of_day_commands
} // namespace testing
} // namespace afterhours
