#pragma once

#include <format>
#include <string>
#include <string_view>

namespace afterhours::testing {

inline std::string escape_json_string(std::string_view in) {
    std::string out;
    out.reserve(in.size());
    for (const char c : in) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            out += std::format("\\u{:04x}",
                               static_cast<unsigned char>(c));
        } else {
            out += c;
        }
    }
    return out;
}

inline std::string json_quote(std::string_view text) {
    return "\"" + escape_json_string(text) + "\"";
}

}
