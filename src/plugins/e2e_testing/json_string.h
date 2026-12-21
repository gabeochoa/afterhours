#pragma once

// JSON string escaping, shared by the e2e headers that write JSON by hand.
//
// Hand-writing it is the point rather than an oversight. The library's Json
// plugin sits on yyjson, and using that means compiling vendor/yyjson/yyjson.c
// as C, so reaching for it here would force a translation unit on every
// header-only consumer that only wanted a screenshot. What these headers
// actually need is much smaller than a JSON library: they know the shape of
// what they're writing, and the only part they don't control is the text that
// came from an app. Two of them had already grown their own escaper, and one
// of those missed the control characters.

#include <format>
#include <string>
#include <string_view>

namespace afterhours {
namespace testing {

// The body of a JSON string, without the surrounding quotes. Bytes at or
// above 0x20 pass through untouched, which is what keeps UTF-8 readable in
// the file instead of turning every non-ASCII name into \u escapes.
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
