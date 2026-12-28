#pragma once

#include <cmath>
#include <format>
#include <string>
#include <string_view>

#include "../math3d.h"
#include "../terminal/arguments.h"
#include "../time_of_day.h"
#include "pending_command.h"

namespace afterhours {
namespace testing {
namespace time_of_day_commands {

inline bool parse_hour(std::string_view text, float &out) {
  const size_t colon = text.find(':');
  if (colon == std::string_view::npos) {
    const std::string word(text);
    const auto value = terminal::Arguments(std::span(&word, 1)).get<float>(0);
    if (!value) return false;
    out = *value;
    return true;
  }
  const std::string parts[] = {std::string(text.substr(0, colon)),
                               std::string(text.substr(colon + 1))};
  const terminal::Arguments args(parts);
  const auto hour = args.get<int>(0);
  const auto minute = args.get<int>(1);
  if (!hour || !minute || *minute < 0 || *minute >= 60) return false;
  out = static_cast<float>(*hour) + static_cast<float>(*minute) / 60.f;
  return true;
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

}
}
}
