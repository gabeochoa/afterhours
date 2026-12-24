// The one results model every test in a run reports through, scripts and
// registered native functions alike, plus the JSON and JUnit writers.
//
// The JSON carries a discovery manifest next to the results because a list
// of what ran cannot tell a reader what was supposed to run: a crashed run,
// a truncated file, and a suite that quietly lost half its scripts all look
// like a smaller green run without one. The runner writes the file at
// discovery with "complete": false and rewrites it as the run ends, so a
// process that dies mid-suite leaves the manifest and the tests it never
// reached behind instead of last week's green file.
#pragma once

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "../../logging.h"

namespace afterhours {
namespace testing {

// Status spellings match tools/e2e_parallel_runner.py, which writes the same
// schema; "not_run" is new on both sides.
enum class TestStatus { NotRun, Passed, Failed, Error, TimedOut, Skipped };

inline std::string_view test_status_name(TestStatus status) {
    switch (status) {
    case TestStatus::NotRun: return "not_run";
    case TestStatus::Passed: return "pass";
    case TestStatus::Failed: return "fail";
    case TestStatus::Error: return "error";
    case TestStatus::TimedOut: return "timeout";
    case TestStatus::Skipped: return "skip";
    }
    return "error";
}

enum class TestKind { E2E, Native };

inline std::string_view test_kind_name(TestKind kind) {
    return kind == TestKind::Native ? "native" : "e2e";
}

// One test's result. `passed` predates the status and stays as the cheap
// question callers already ask; only a pass sets it now, so an unrun or
// skipped test no longer reads as a pass. The writers derive everything
// from `status`, so the two can't drift in a file even if a caller built
// the struct by hand and set only one of them.
struct ScriptResult {
    // Stable within a run and unique across kinds: "e2e:menu",
    // "native:save_roundtrip". A second test that would take the same id
    // gets "#2" rather than merging into the first.
    std::string id;
    TestKind kind = TestKind::E2E;
    std::string name;
    std::string path;  // empty for native tests
    bool expected_to_pass = true;
    bool passed = false;
    int error_count = 0;
    int validation_failures = 0;
    bool timed_out = false;
    TestStatus status = TestStatus::NotRun;
    // Why it failed, timed out, or passed a test that was expected to fail.
    // The log has the detail; this is the line a reader needs without it.
    std::string message;
    std::string skip_reason;
    // Wall seconds, where the runner measured them. Skipped and unrun
    // tests have none, and the writers say so instead of printing 0.
    std::optional<double> duration_seconds;

    void set_status(TestStatus next) {
        status = next;
        passed = next == TestStatus::Passed;
        timed_out = next == TestStatus::TimedOut;
    }
    bool is_red() const {
        return status == TestStatus::Failed || status == TestStatus::Error ||
               status == TestStatus::TimedOut;
    }
};

inline constexpr int kTestManifestVersion = 1;

// A whole run: what discovery found, how each test ended, and the mode the
// caller asked for next to the one the host says it got. Modes are plain
// strings ("headless", "windowed", "unknown") because the runner doesn't
// own the backend; the host reports the actual one after init, and a known
// mismatch fails the run rather than passing in a mode nobody asked for.
struct TestRunReport {
    std::string requested_mode = "unknown";
    std::string actual_mode = "unknown";
    std::vector<ScriptResult> tests;
    // Discovery and registration problems no single test owns: an empty
    // directory, a duplicate native name, a skip that named no test.
    std::vector<std::string> run_errors;
    // The runner reached the end. is_complete() also wants every test
    // accounted for, so this alone can't make an unfinished suite whole.
    bool finished = false;

    bool mode_mismatch() const {
        const auto known = [](const std::string &mode) {
            return !mode.empty() && mode != "unknown";
        };
        return known(requested_mode) && known(actual_mode) &&
               requested_mode != actual_mode;
    }
    bool is_complete() const {
        if (!finished) return false;
        for (const auto &test : tests)
            if (test.status == TestStatus::NotRun) return false;
        return true;
    }
    bool success() const {
        if (!is_complete() || tests.empty() || !run_errors.empty() ||
            mode_mismatch())
            return false;
        for (const auto &test : tests)
            if (test.is_red()) return false;
        return true;
    }
    // One rule for scripts, native tests, and the suite itself.
    int exit_code() const { return success() ? 0 : 1; }
    int count(TestStatus status) const {
        int n = 0;
        for (const auto &test : tests) n += test.status == status ? 1 : 0;
        return n;
    }
};

// Handed to a registered native test. fail() counts the way a failed script
// command counts, so a native test can report everything it found instead
// of stopping at the first problem. skip() is for a test that probed its
// environment and can't run; failures recorded before it still fail,
// because a test that already found a problem didn't skip.
class NativeTestContext {
   public:
    void fail(std::string message) {
        failures_.push_back(message.empty() ? "failed" : std::move(message));
    }
    void check(bool condition, std::string message) {
        if (!condition) fail(std::move(message));
    }
    void skip(std::string reason) {
        skip_reason_ = reason.empty() ? "skipped by the test" : std::move(reason);
    }

    const std::vector<std::string> &failures() const { return failures_; }
    const std::string &skip_reason() const { return skip_reason_; }

   private:
    std::vector<std::string> failures_;
    std::string skip_reason_;
};

using NativeTestFn = std::function<void(NativeTestContext &)>;

namespace detail {

// Invalid UTF-8 can't go in JSON or XML and expect a parser to survive it,
// and script names and messages come from the filesystem and from games.
// Decode strictly -- no overlong forms, no surrogates, nothing past
// U+10FFFF -- and let each writer decide what a codepoint becomes.
struct DecodedChar {
    std::uint32_t codepoint;
    std::size_t bytes;
    bool valid;
};

inline DecodedChar decode_utf8(std::string_view text, std::size_t at) {
    const auto byte = [&](std::size_t i) {
        return static_cast<unsigned char>(text[at + i]);
    };
    const unsigned char lead = byte(0);
    if (lead < 0x80) return {lead, 1, true};
    std::size_t len = 0;
    std::uint32_t cp = 0;
    if ((lead & 0xE0) == 0xC0) { len = 2; cp = lead & 0x1F; }
    else if ((lead & 0xF0) == 0xE0) { len = 3; cp = lead & 0x0F; }
    else if ((lead & 0xF8) == 0xF0) { len = 4; cp = lead & 0x07; }
    else return {0xFFFD, 1, false};
    if (at + len > text.size()) return {0xFFFD, 1, false};
    for (std::size_t i = 1; i < len; ++i) {
        const unsigned char next = byte(i);
        if ((next & 0xC0) != 0x80) return {0xFFFD, 1, false};
        cp = (cp << 6) | (next & 0x3F);
    }
    constexpr std::uint32_t floor_for_len[] = {0, 0, 0x80, 0x800, 0x10000};
    if (cp < floor_for_len[len] || cp > 0x10FFFF ||
        (cp >= 0xD800 && cp <= 0xDFFF))
        return {0xFFFD, 1, false};
    return {cp, len, true};
}

inline std::string encode_utf8(std::uint32_t cp) {
    std::string out;
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
    return out;
}

inline std::string json_quote(std::string_view text) {
    std::string out = "\"";
    for (std::size_t i = 0; i < text.size();) {
        const DecodedChar decoded = decode_utf8(text, i);
        i += decoded.bytes;
        const std::uint32_t cp = decoded.valid ? decoded.codepoint : 0xFFFD;
        if (cp == '"' || cp == '\\') {
            out += '\\';
            out += static_cast<char>(cp);
        } else if (cp < 0x20) {
            out += std::format("\\u{:04x}", cp);
        } else {
            out += encode_utf8(cp);
        }
    }
    return out + "\"";
}

// XML 1.0 won't take most control characters even as numeric references, so
// they become U+FFFD where JSON would keep them as \uXXXX. Tab, newline,
// and carriage return go in as references because a parser normalises the
// literal forms inside an attribute and the value wouldn't read back.
inline std::string xml_escape(std::string_view text) {
    std::string out;
    for (std::size_t i = 0; i < text.size();) {
        const DecodedChar decoded = decode_utf8(text, i);
        i += decoded.bytes;
        std::uint32_t cp = decoded.valid ? decoded.codepoint : 0xFFFD;
        const bool xml_char = cp == 0x9 || cp == 0xA || cp == 0xD ||
                              (cp >= 0x20 && cp <= 0xD7FF) ||
                              (cp >= 0xE000 && cp <= 0xFFFD) ||
                              (cp >= 0x10000 && cp <= 0x10FFFF);
        if (!xml_char) cp = 0xFFFD;
        switch (cp) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&apos;"; break;
        case '\t': out += "&#9;"; break;
        case '\n': out += "&#10;"; break;
        case '\r': out += "&#13;"; break;
        default: out += encode_utf8(cp); break;
        }
    }
    return out;
}

inline std::string seconds_text(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0.0) seconds = 0.0;
    return std::format("{:.6f}", seconds);
}

// The line a red test reports when its message is empty, which happens for
// hand-built reports and for results written before a runner set one.
inline std::string result_message(const ScriptResult &test) {
    if (!test.message.empty()) return test.message;
    switch (test.status) {
    case TestStatus::Failed:
    case TestStatus::Error:
        return std::format("{} error{}", test.error_count,
                           test.error_count == 1 ? "" : "s");
    case TestStatus::TimedOut: return "timed out";
    case TestStatus::NotRun: return "did not run";
    default: return {};
    }
}

// Problems with the run itself, for the synthetic JUnit testcase that keeps
// an empty or mis-moded suite from reading as green in CI.
inline std::vector<std::string> runner_problems(const TestRunReport &report) {
    std::vector<std::string> problems = report.run_errors;
    if (report.tests.empty() && problems.empty())
        problems.push_back("no tests were discovered");
    if (report.mode_mismatch())
        problems.push_back(std::format("requested {} mode, ran in {} mode",
                                       report.requested_mode,
                                       report.actual_mode));
    if (!report.is_complete() && !report.tests.empty() &&
        report.count(TestStatus::NotRun) == 0)
        problems.push_back("the run did not finish");
    return problems;
}

inline bool write_atomically(const std::string &path, const std::string &text,
                             const char *what) {
    const std::string tmp = path + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << text;
        if (!out.flush()) {
            log_error("[E2E] cannot write {} to {}", what, tmp);
            return false;
        }
    }
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        log_error("[E2E] cannot move {} into {}: {}", what, path, ec.message());
        return false;
    }
    return true;
}

}  // namespace detail

// Schema, version 1. The keys that existed before the manifest keep their
// meanings -- "run" is how many tests the run accounts for, skips included,
// the way the parallel runner always counted it -- and the manifest is what
// makes them checkable. test_results_reader.h is the reader that checks.
inline std::string test_results_json(const TestRunReport &report) {
    std::string manifest;
    std::string scripts;
    for (const auto &test : report.tests) {
        manifest += std::format(
            "{}\n      {{\"id\": {}, \"kind\": {}, \"name\": {}, \"path\": {}, "
            "\"expected_to_pass\": {}, \"skip_reason\": {}}}",
            manifest.empty() ? "" : ",", detail::json_quote(test.id),
            detail::json_quote(test_kind_name(test.kind)),
            detail::json_quote(test.name), detail::json_quote(test.path),
            test.expected_to_pass, detail::json_quote(test.skip_reason));
        scripts += std::format(
            "{}\n    {{\"name\": {}, \"path\": {}, \"passed\": {}, "
            "\"expected_to_pass\": {}, \"errors\": {}, \"timed_out\": {}, "
            "\"id\": {}, \"kind\": {}, \"status\": {}, \"message\": {}, "
            "\"skip_reason\": {}, \"duration_seconds\": {}}}",
            scripts.empty() ? "" : ",", detail::json_quote(test.name),
            detail::json_quote(test.path),
            test.status == TestStatus::Passed, test.expected_to_pass,
            test.error_count, test.status == TestStatus::TimedOut,
            detail::json_quote(test.id),
            detail::json_quote(test_kind_name(test.kind)),
            detail::json_quote(test_status_name(test.status)),
            detail::json_quote(detail::result_message(test)),
            detail::json_quote(test.skip_reason),
            test.duration_seconds
                ? detail::seconds_text(*test.duration_seconds)
                : std::string("null"));
    }
    std::string errors;
    for (const auto &error : report.run_errors)
        errors += std::format("{}{}", errors.empty() ? "" : ", ",
                              detail::json_quote(error));
    const int failed = report.count(TestStatus::Failed) +
                       report.count(TestStatus::Error) +
                       report.count(TestStatus::TimedOut);
    return std::format(
        "{{\n"
        "  \"manifest\": {{\n"
        "    \"version\": {},\n"
        "    \"requested_mode\": {},\n"
        "    \"actual_mode\": {},\n"
        "    \"tests\": [{}\n"
        "    ]\n"
        "  }},\n"
        "  \"scripts\": [{}\n"
        "  ],\n"
        "  \"run\": {},\n"
        "  \"passed\": {},\n"
        "  \"failed\": {},\n"
        "  \"skipped\": {},\n"
        "  \"not_run\": {},\n"
        "  \"run_errors\": [{}],\n"
        "  \"success\": {},\n"
        "  \"complete\": {}\n"
        "}}\n",
        kTestManifestVersion, detail::json_quote(report.requested_mode),
        detail::json_quote(report.actual_mode), manifest, scripts,
        report.tests.size(), report.count(TestStatus::Passed), failed,
        report.count(TestStatus::Skipped), report.count(TestStatus::NotRun),
        errors, report.success(), report.is_complete());
}

// JUnit for CI. An assertion that didn't hold is a failure; a timeout, a
// script that wouldn't parse, a native test that threw, and a test the run
// never reached are errors, because the test didn't get to say anything
// about the game. Times appear only where the runner measured one.
inline std::string test_results_junit_xml(const TestRunReport &report,
                                          std::string_view suite = "afterhours") {
    const std::vector<std::string> problems = detail::runner_problems(report);
    const int errors = report.count(TestStatus::Error) +
                       report.count(TestStatus::TimedOut) +
                       report.count(TestStatus::NotRun) +
                       (problems.empty() ? 0 : 1);
    // A suite time built from the tests that happened to be timed would
    // understate the run, so it needs every test timed and no runner error.
    std::optional<double> total;
    if (problems.empty() && !report.tests.empty()) {
        total = 0.0;
        for (const auto &test : report.tests) {
            if (!test.duration_seconds) { total.reset(); break; }
            *total += *test.duration_seconds;
        }
    }

    std::string out = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    out += std::format(
        "<testsuite name=\"{}\" tests=\"{}\" failures=\"{}\" errors=\"{}\" "
        "skipped=\"{}\"{}>\n",
        detail::xml_escape(suite),
        report.tests.size() + (problems.empty() ? 0 : 1),
        report.count(TestStatus::Failed), errors,
        report.count(TestStatus::Skipped),
        total ? std::format(" time=\"{}\"", detail::seconds_text(*total))
              : std::string{});
    out += "  <properties>\n";
    const auto property = [&](std::string_view name, std::string_view value) {
        out += std::format("    <property name=\"{}\" value=\"{}\"/>\n", name,
                           detail::xml_escape(value));
    };
    property("manifest_version", std::to_string(kTestManifestVersion));
    property("requested_mode", report.requested_mode);
    property("actual_mode", report.actual_mode);
    property("complete", report.is_complete() ? "true" : "false");
    out += "  </properties>\n";

    if (!problems.empty()) {
        std::string joined;
        for (const auto &problem : problems)
            joined += (joined.empty() ? "" : "; ") + problem;
        out += std::format(
            "  <testcase classname=\"afterhours.runner\" name=\"discovery\">\n"
            "    <error message=\"{}\" type=\"error\"/>\n"
            "  </testcase>\n",
            detail::xml_escape(joined));
    }
    for (const auto &test : report.tests) {
        const std::string opening = std::format(
            "  <testcase classname=\"{}\" name=\"{}\"{}{}",
            detail::xml_escape(test_kind_name(test.kind)),
            detail::xml_escape(test.name),
            test.path.empty()
                ? std::string{}
                : std::format(" file=\"{}\"", detail::xml_escape(test.path)),
            test.duration_seconds
                ? std::format(" time=\"{}\"",
                              detail::seconds_text(*test.duration_seconds))
                : std::string{});
        const std::string message = detail::result_message(test);
        switch (test.status) {
        case TestStatus::Passed:
            if (message.empty()) {
                out += opening + "/>\n";
            } else {
                out += opening + ">\n    <system-out>" +
                       detail::xml_escape(message) +
                       "</system-out>\n  </testcase>\n";
            }
            break;
        case TestStatus::Skipped:
            out += std::format(
                "{}>\n    <skipped message=\"{}\"/>\n  </testcase>\n", opening,
                detail::xml_escape(test.skip_reason.empty() ? "skipped"
                                                            : test.skip_reason));
            break;
        case TestStatus::Failed:
            out += std::format(
                "{}>\n    <failure message=\"{}\" type=\"failure\"/>\n"
                "  </testcase>\n",
                opening, detail::xml_escape(message));
            break;
        case TestStatus::Error:
        case TestStatus::TimedOut:
        case TestStatus::NotRun:
            out += std::format(
                "{}>\n    <error message=\"{}\" type=\"{}\"/>\n"
                "  </testcase>\n",
                opening, detail::xml_escape(message),
                test_status_name(test.status));
            break;
        }
    }
    return out + "</testsuite>\n";
}

inline bool write_test_results_json(const std::string &path,
                                    const TestRunReport &report) {
    return detail::write_atomically(path, test_results_json(report), "results");
}

inline bool write_test_results_junit(const std::string &path,
                                     const TestRunReport &report) {
    return detail::write_atomically(path, test_results_junit_xml(report),
                                    "JUnit results");
}

}  // namespace testing
}  // namespace afterhours
