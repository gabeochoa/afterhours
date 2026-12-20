#pragma once

#include <array>
#include <chrono>
#include <ctime>
#include <cstdint>
#include <format>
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


namespace local_time_detail {
inline bool digits(std::string_view s, size_t at, size_t n, int &out) {
  if (at + n > s.size()) return false;
  out = 0;
  for (size_t i = at; i < at + n; ++i) {
    if (s[i] < '0' || s[i] > '9') return false;
    out = out * 10 + (s[i] - '0');
  }
  return true;
}
inline std::int64_t days_from_civil(int y, int m, int d) {
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const int yoe = y - era * 400;
  const int mp = (m + 9) % 12;
  const int doy = (153 * mp + 2) / 5 + d - 1;
  const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return static_cast<std::int64_t>(era) * 146097 + doe - 719468;
}
} // namespace local_time_detail

// Strict ISO 8601: 2026-02-17T14:30:00, optional fraction, then Z or an
// offset (+05:00, +0500, +05). No zone means UTC, as floatinghotel's git
// dates assumed. Anything else, including February 30, is nullopt rather
// than a silently normalized date.
[[nodiscard]] inline std::optional<std::chrono::system_clock::time_point>
parse_iso8601(std::string_view s) {
  using namespace local_time_detail;
  int y, mo, d, h, mi, sec;
  if (s.size() < 19 || s[4] != '-' || s[7] != '-' ||
      (s[10] != 'T' && s[10] != ' ') || s[13] != ':' || s[16] != ':' ||
      !digits(s, 0, 4, y) || !digits(s, 5, 2, mo) || !digits(s, 8, 2, d) ||
      !digits(s, 11, 2, h) || !digits(s, 14, 2, mi) || !digits(s, 17, 2, sec))
    return std::nullopt;
  const bool leap = y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
  static constexpr std::array<int, 12> days = {31,28,31,30,31,30,31,31,30,31,30,31};
  if (mo < 1 || mo > 12 || d < 1 || d > days[mo - 1] + (mo == 2 && leap) ||
      h > 23 || mi > 59 || sec > 60)
    return std::nullopt;
  if (sec == 60) sec = 59; // a leap second clamps, it does not roll the minute
  size_t at = 19;
  std::int64_t millis = 0;
  if (at < s.size() && s[at] == '.') {
    ++at;
    size_t first = at;
    int scale = 100;
    while (at < s.size() && s[at] >= '0' && s[at] <= '9') {
      if (scale) { millis += (s[at] - '0') * scale; scale /= 10; }
      ++at;
    }
    if (at == first) return std::nullopt;
  }
  std::int64_t offset = 0;
  if (at < s.size() && (s[at] == 'Z' || s[at] == 'z')) {
    ++at;
  } else if (at < s.size() && (s[at] == '+' || s[at] == '-')) {
    const int sign = s[at++] == '+' ? 1 : -1;
    int oh, om = 0;
    if (!digits(s, at, 2, oh)) return std::nullopt;
    at += 2;
    if (at < s.size() && s[at] == ':') ++at;
    if (at < s.size()) {
      if (!digits(s, at, 2, om)) return std::nullopt;
      at += 2;
    }
    if (oh > 23 || om > 59) return std::nullopt;
    offset = sign * (oh * 3600 + om * 60);
  }
  if (at != s.size()) return std::nullopt;
  const std::int64_t epoch = days_from_civil(y, mo, d) * 86400 + h * 3600 +
                             mi * 60 + sec - offset;
  return std::chrono::system_clock::time_point(
      std::chrono::seconds(epoch) + std::chrono::milliseconds(millis));
}

// Compact age ("now", "5m", "3h", "2d", "4w", "3mo", "1y") against an
// explicit now, so a frame's rows agree and tests need no clock. Future
// times read "now"; the epoch and earlier read empty, for unset stamps.
[[nodiscard]] inline std::string
relative_time(std::chrono::system_clock::time_point when,
              std::chrono::system_clock::time_point now) {
  const auto epoch = std::chrono::duration_cast<std::chrono::seconds>(
      when.time_since_epoch()).count();
  if (epoch <= 0) return "";
  std::int64_t s = std::chrono::duration_cast<std::chrono::seconds>(now - when).count();
  if (s < 60) return "now";
  if (s / 60 < 60) return std::format("{}m", s / 60);
  if (s / 3600 < 24) return std::format("{}h", s / 3600);
  const std::int64_t days = s / 86400;
  if (days < 7) return std::format("{}d", days);
  if (days < 30) return std::format("{}w", days / 7);
  if (days < 365) return std::format("{}mo", days / 30);
  return std::format("{}y", days / 365);
}

} // namespace afterhours
