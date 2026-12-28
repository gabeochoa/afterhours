#pragma once

#include <array>
#include <chrono>
#include <optional>
#include <string_view>

#include "config.h"

namespace afterhours {

struct SerializableLocalDateTime {
  int year = 0;
  int month = 1;
  int day = 1;
  int weekday = 0;
  int hour = 0;
  int minute = 0;
  int second = 0;

  [[nodiscard]] std::string_view weekday_name() const {
    static constexpr std::array<std::string_view, 7> names = {
        "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    return names[static_cast<size_t>(weekday)];
  }
  [[nodiscard]] std::string_view month_name() const {
    static constexpr std::array<std::string_view, 12> names = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    return names[static_cast<size_t>(month - 1)];
  }
};

[[nodiscard]] std::optional<SerializableLocalDateTime>
to_local_time(std::chrono::system_clock::time_point when);

[[nodiscard]] std::optional<SerializableLocalDateTime> local_time_now();

} // namespace afterhours

#ifndef AH_COMPILED
#include "local_time_impl.h"
#endif
