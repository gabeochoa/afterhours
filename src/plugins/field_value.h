#pragma once

// Text <-> value for a described field, shared by settings tables and the
// inspector. Separate from settings_table.h on purpose: that header brings
// settings.h and JSON with it, and a debug panel should not link either.

#include <charconv>
#include <cmath>
#include <format>
#include <string>
#include <string_view>
#include <type_traits>

namespace afterhours::field_value {

template <typename M> bool parse(std::string_view s, M &out) {
  if constexpr (std::is_same_v<M, bool>) {
    if (s == "true" || s == "1" || s == "yes" || s == "on") out = true;
    else if (s == "false" || s == "0" || s == "no" || s == "off") out = false;
    else return false;
    return true;
  } else if constexpr (std::is_same_v<M, std::string>) {
    out = std::string(s);
    return true;
  } else {
    // from_chars rejects a leading + and spaces that stoll/stod took; keep
    // accepting them, but overflow and non-finite values now fail instead
    // of truncating into the member.
    while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
    if (!s.empty() && s.front() == '+') s.remove_prefix(1);
    M value{};
    const auto r = std::from_chars(s.data(), s.data() + s.size(), value);
    if (r.ec != std::errc{} || r.ptr != s.data() + s.size())
      return false;
    if constexpr (std::is_floating_point_v<M>)
      if (!std::isfinite(value)) return false;
    out = value;
    return true;
  }
}

template <typename M> std::string format(const M &value) {
  if constexpr (std::is_same_v<M, bool>)
    return value ? "true" : "false";
  else if constexpr (std::is_same_v<M, std::string>)
    return value;
  else
    return std::format("{}", value);
}

} // namespace afterhours::field_value
