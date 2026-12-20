#pragma once

#include "local_time.h"

#include <ctime>

namespace afterhours {

AH_DEF std::optional<SerializableLocalDateTime>
to_local_time(std::chrono::system_clock::time_point when) {
  const std::time_t t = std::chrono::system_clock::to_time_t(when);
  std::tm tm{};
#if defined(_WIN32)
  if (localtime_s(&tm, &t) != 0)
    return std::nullopt;
#else
  if (localtime_r(&t, &tm) == nullptr)
    return std::nullopt;
#endif
  return SerializableLocalDateTime{tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                       tm.tm_wday,        tm.tm_hour,    tm.tm_min,
                       tm.tm_sec};
}

AH_DEF std::optional<SerializableLocalDateTime> local_time_now() {
  return to_local_time(std::chrono::system_clock::now());
}

} // namespace afterhours
