#pragma once

#include <cmath>
#include <optional>
#include <string>
#include <string_view>

namespace afterhours {

// Rejects trailing garbage ("1.0abc") and non-finite ("nan", "inf").
inline std::optional<float> parse_float(std::string_view text) {
  const std::string owned(text);
  try {
    size_t consumed = 0;
    const float value = std::stof(owned, &consumed);
    if (consumed != owned.size() || !std::isfinite(value))
      return std::nullopt;
    return value;
  } catch (...) {
    return std::nullopt;
  }
}

} // namespace afterhours
