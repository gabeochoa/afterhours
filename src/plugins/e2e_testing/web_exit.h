#pragma once

// How a browser harness knows the suite ended. Scraping console.log for a
// PASS line breaks when the wording changes, when a game logs something
// similar, and when the tab dies halfway and the last line seen was from
// the previous script. One object, written by the runner:
//
//   window.__afterhoursE2E =
//     {status: "running"|"passed"|"failed", passed, failed, errors: [...]}
//
// Running is published too, so a harness can tell "still going" from "the
// page never started", which are different bugs. Native builds keep the
// same state in-process, so the hook is testable without a browser and a
// desktop harness can read it without parsing anything.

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

inline std::string e2e_exit_status_json(const E2EExitStatus &state) {
    const auto quote = [](const std::string &text) {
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
    };
    std::string errors;
    for (const auto &error : state.errors) {
        if (!errors.empty()) errors += ",";
        errors += quote(error);
    }
    return std::format(
        "{{\"status\":{},\"passed\":{},\"failed\":{},\"errors\":[{}]}}",
        quote(state.status), state.passed, state.failed, errors);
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
