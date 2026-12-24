#pragma once

// Hand-written to keep these headers header-only; yyjson would require its C unit.

#include <format>
#include <string>
#include <string_view>

namespace afterhours {
namespace testing {

inline std::string escape_json_string(std::string_view in) {
  std::string out;
  out.reserve(in.size());
  for (const char ch : in) {
    const auto c = static_cast<unsigned char>(ch);
    switch (c) {
    case '"': out += "\\\""; break;
    case '\\': out += "\\\\"; break;
    case '\b': out += "\\b"; break;
    case '\f': out += "\\f"; break;
    case '\n': out += "\\n"; break;
    case '\r': out += "\\r"; break;
    case '\t': out += "\\t"; break;
    default:
      if (c < 0x20)
        out += std::format("\\u{:04x}", static_cast<int>(c));
      else
        out += ch;
      break;
    }
  }
  return out;
}

inline std::string json_quote(std::string_view in) {
  return "\"" + escape_json_string(in) + "\"";
}

} // namespace testing
} // namespace afterhours
