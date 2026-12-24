#pragma once

// Suite answer for harnesses: window.__afterhoursE2E = {status, passed,
// failed, errors} on the web, the same state in-process elsewhere.

#include <format>
#include <string>
#include <vector>

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif

namespace afterhours::testing {

struct E2EExitStatus {
    std::string status = "idle"; // idle until a runner loads something
    int passed = 0;
    int failed = 0;
    std::vector<std::string> errors;
};

inline E2EExitStatus &e2e_exit_status() {
    static E2EExitStatus state;
    return state;
}

inline std::string json_quote(const std::string &text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            out += std::format("\\u{:04x}", static_cast<int>(c));
        } else {
            out += c;
        }
    }
    return out + "\"";
}

inline std::string e2e_exit_status_json(const E2EExitStatus &state) {
    std::string errors;
    for (const auto &error : state.errors) {
        if (!errors.empty()) errors += ",";
        errors += json_quote(error);
    }
    return std::format(
        "{{\"status\":{},\"passed\":{},\"failed\":{},\"errors\":[{}]}}",
        json_quote(state.status), state.passed, state.failed, errors);
}

inline void publish_e2e_exit_status(E2EExitStatus state) {
    e2e_exit_status() = state;
#if defined(__EMSCRIPTEN__)
    const std::string json = e2e_exit_status_json(state);
    EM_ASM({ window.__afterhoursE2E = JSON.parse(UTF8ToString($0)); },
           json.c_str());
#endif
}

} // namespace afterhours::testing
