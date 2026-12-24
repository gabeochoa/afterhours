#pragma once

#include <array>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <optional>
#include <string>
#include <string_view>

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

[[nodiscard]] inline std::optional<SerializableLocalDateTime>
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

[[nodiscard]] inline std::optional<SerializableLocalDateTime> local_time_now() {
  return to_local_time(std::chrono::system_clock::now());
}

// ISO 8601 in and out, plus the relative phrasing a save list or a "last
// played" line wants. Games kept writing these beside their save screens,
// and the copies disagreed about offsets, so a timestamp one game wrote
// with a +02:00 suffix came back two hours off in another.

namespace local_time_detail {
inline bool digits(std::string_view s, size_t at, size_t n, int &out) {
  if (at + n > s.size())
    return false;
  out = 0;
  for (size_t i = at; i < at + n; ++i) {
    if (s[i] < '0' || s[i] > '9')
      return false;
    out = out * 10 + (s[i] - '0');
  }
  return true;
}
} // namespace local_time_detail

// Accepts "2026-12-24", "2026-12-24T13:45", "2026-12-24 13:45:09.25" and any
// of those with Z, +02, +0200 or +02:00 on the end. A missing offset means
// UTC, stated here rather than guessed from the machine, because a save
// written on one machine and read on another has to mean one instant.
// Anything else, including a real-looking February 30th, is nullopt.
[[nodiscard]] inline std::optional<std::chrono::system_clock::time_point>
parse_iso8601(std::string_view s) {
  using local_time_detail::digits;
  int year = 0, month = 0, day = 0;
  if (!digits(s, 0, 4, year) || s.size() < 10 || s[4] != '-' ||
      !digits(s, 5, 2, month) || s[7] != '-' || !digits(s, 8, 2, day))
    return std::nullopt;
  const std::chrono::year_month_day date{std::chrono::year{year},
                                         std::chrono::month{
                                             static_cast<unsigned>(month)},
                                         std::chrono::day{
                                             static_cast<unsigned>(day)}};
  if (!date.ok())
    return std::nullopt;
  std::chrono::system_clock::time_point when =
      std::chrono::sys_days{date};
  size_t at = 10;
  if (at == s.size())
    return when;
  if (s[at] != 'T' && s[at] != 't' && s[at] != ' ')
    return std::nullopt;
  ++at;
  int hour = 0, minute = 0, second = 0;
  if (!digits(s, at, 2, hour) || at + 5 > s.size() || s[at + 2] != ':' ||
      !digits(s, at + 3, 2, minute))
    return std::nullopt;
  at += 5;
  long long millis = 0;
  if (at < s.size() && s[at] == ':') {
    if (!digits(s, at + 1, 2, second))
      return std::nullopt;
    at += 3;
    if (at < s.size() && (s[at] == '.' || s[at] == ',')) {
      size_t end = at + 1;
      long long scale = 100;
      while (end < s.size() && s[end] >= '0' && s[end] <= '9') {
        if (scale > 0) {
          millis += (s[end] - '0') * scale;
          scale /= 10;
        }
        ++end;
      }
      if (end == at + 1)
        return std::nullopt;
      at = end;
    }
  }
  if (hour > 23 || minute > 59 || second > 60)
    return std::nullopt;
  // A leap second lands on the first second of the next minute, which is
  // where every other parser that doesn't carry a leap table puts it.
  when += std::chrono::hours{hour} + std::chrono::minutes{minute} +
          std::chrono::seconds{second} + std::chrono::milliseconds{millis};
  if (at == s.size())
    return when;
  if (s[at] == 'Z' || s[at] == 'z')
    return at + 1 == s.size() ? std::optional{when} : std::nullopt;
  if (s[at] != '+' && s[at] != '-')
    return std::nullopt;
  const int sign = s[at] == '-' ? -1 : 1;
  int off_hour = 0, off_minute = 0;
  if (!digits(s, at + 1, 2, off_hour))
    return std::nullopt;
  at += 3;
  if (at < s.size() && s[at] == ':')
    ++at;
  if (at < s.size()) {
    if (!digits(s, at, 2, off_minute))
      return std::nullopt;
    at += 2;
  }
  if (at != s.size() || off_hour > 14 || off_minute > 59)
    return std::nullopt;
  return when - sign * (std::chrono::hours{off_hour} +
                        std::chrono::minutes{off_minute});
}

// "2026-12-24T13:45:09Z", always UTC, with milliseconds only when the
// instant carries them. Round-trips through parse_iso8601.
[[nodiscard]] inline std::string
format_iso8601_utc(std::chrono::system_clock::time_point when) {
  const auto days = std::chrono::floor<std::chrono::days>(when);
  const std::chrono::year_month_day date{days};
  const std::chrono::hh_mm_ss time{when - days};
  char buf[40];
  const long long ms = static_cast<long long>(
      std::chrono::duration_cast<std::chrono::milliseconds>(time.subseconds())
          .count());
  if (ms)
    std::snprintf(buf, sizeof buf, "%04d-%02u-%02uT%02d:%02d:%02d.%03lldZ",
                  static_cast<int>(date.year()),
                  static_cast<unsigned>(date.month()),
                  static_cast<unsigned>(date.day()),
                  static_cast<int>(time.hours().count()),
                  static_cast<int>(time.minutes().count()),
                  static_cast<int>(time.seconds().count()), ms);
  else
    std::snprintf(buf, sizeof buf, "%04d-%02u-%02uT%02d:%02d:%02dZ",
                  static_cast<int>(date.year()),
                  static_cast<unsigned>(date.month()),
                  static_cast<unsigned>(date.day()),
                  static_cast<int>(time.hours().count()),
                  static_cast<int>(time.minutes().count()),
                  static_cast<int>(time.seconds().count()));
  return buf;
}

// English only, and deliberately coarse: a month is 30 days here, because
// "3 months ago" is a save list, not a calendar. A game that localises
// should take the duration and phrase it itself.
[[nodiscard]] inline std::string
relative_time(std::chrono::system_clock::time_point when,
              std::chrono::system_clock::time_point now) {
  const long long seconds = static_cast<long long>(
      std::chrono::duration_cast<std::chrono::seconds>(now - when).count());
  const bool future = seconds < 0;
  const long long n = future ? -seconds : seconds;
  if (n < 60)
    return "just now";
  struct Unit {
    long long seconds;
    const char *name;
  };
  static constexpr Unit units[] = {
      {365LL * 24 * 3600, "year"}, {30LL * 24 * 3600, "month"},
      {7LL * 24 * 3600, "week"},   {24LL * 3600, "day"},
      {3600, "hour"},              {60, "minute"},
  };
  for (const Unit &unit : units) {
    if (n < unit.seconds)
      continue;
    const long long count = n / unit.seconds;
    std::string text = std::to_string(count) + " " + unit.name +
                       (count == 1 ? "" : "s");
    return future ? "in " + text : text + " ago";
  }
  return "just now";
}

[[nodiscard]] inline std::string
relative_time(std::chrono::system_clock::time_point when) {
  return relative_time(when, std::chrono::system_clock::now());
}

} // namespace afterhours
