#pragma once

// JSON string escaping without the JSON document library. Writers that only
// emit a line shouldn't have to link yyjson to quote a name correctly.

#include <string>
#include <string_view>

namespace afterhours {

inline void append_json_escaped(std::string &out, std::string_view text) {
  static constexpr char hex[] = "0123456789abcdef";
  for (const unsigned char c : text) {
    switch (c) {
    case '"': out += "\\\""; break;
    case '\\': out += "\\\\"; break;
    case '\n': out += "\\n"; break;
    case '\r': out += "\\r"; break;
    case '\t': out += "\\t"; break;
    case '\b': out += "\\b"; break;
    case '\f': out += "\\f"; break;
    default:
      if (c < 0x20) {
        out += "\\u00";
        out += hex[c >> 4];
        out += hex[c & 0x0F];
      } else {
        out += static_cast<char>(c);
      }
    }
  }
}

inline std::string escape_json_string(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  append_json_escaped(out, text);
  return out;
}

} // namespace afterhours
