#pragma once

// Text to value, with no logging or registry attached: backends and
// Objective-C++ units can include this where tunable.h can't go.

#include <cctype>
#include <cstdlib>
#include <string>
#include <string_view>
#include <type_traits>

namespace afterhours::text_parse {

inline std::string_view trim(std::string_view s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
  return s;
}
inline std::string lower(std::string_view s) {
  std::string out;
  for (char c : s) out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return out;
}
template <typename T> bool parse_value(std::string_view text, T &out);
template <> inline bool parse_value<bool>(std::string_view text, bool &out) {
  const std::string v = lower(trim(text));
  if (v == "true" || v == "1" || v == "on" || v == "yes") { out = true; return true; }
  if (v == "false" || v == "0" || v == "off" || v == "no") { out = false; return true; }
  return false;
}
template <> inline bool parse_value<std::string>(std::string_view text, std::string &out) {
  out = std::string(trim(text));
  return true;
}
template <typename T> requires (std::is_integral_v<T> && !std::is_same_v<T, bool>)
bool parse_value(std::string_view text, T &out) {
  const std::string s(trim(text));
  if (s.empty()) return false;
  char *end = nullptr;
  const long long v = std::strtoll(s.c_str(), &end, 10);
  if (end != s.c_str() + s.size()) return false;
  out = static_cast<T>(v);
  return static_cast<long long>(out) == v;
}
template <typename T> requires std::is_floating_point_v<T>
bool parse_value(std::string_view text, T &out) {
  const std::string s(trim(text));
  if (s.empty()) return false;
  char *end = nullptr;
  const double v = std::strtod(s.c_str(), &end);
  if (end != s.c_str() + s.size()) return false;
  out = static_cast<T>(v);
  return true;
}
} // namespace afterhours::text_parse
