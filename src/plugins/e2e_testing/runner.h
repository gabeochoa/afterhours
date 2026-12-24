// E2E Testing Framework - Script Runner
// DSL parser and command dispatch
#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>
#include <string_view>

#include "../../logging.h"
#include "command_handlers.h"
#include "test_results.h"

namespace afterhours {
namespace testing {

// ScriptResult lives in test_results.h with the rest of the results model,
// because the JSON and JUnit writers shouldn't need the command handlers.

struct ParsedCommand {
    std::string name;  // Command name (e.g., "type", "click", "my_custom_cmd")
    std::vector<std::string> args;
    int line_number = 0;
    float wait_seconds = 0.0f;  // Time to wait after this command
    // Ticks to wait, counted rather than timed. `wait_frames` means frames.
    int wait_ticks = 0;
    // `wait_until SECONDS cmd ...`: retry cmd until it passes or this runs out.
    float wait_until_seconds = 0.0f;
    float wall_seconds = 0.0f;
    std::string parse_error;
};

namespace detail {

struct ScriptArguments {
    std::istream &input;
    std::string error;

    bool empty() {
        input >> std::ws;
        return input.peek() == std::char_traits<char>::eof();
    }

    std::string next() {
        if (empty()) return {};
        std::string result;
        bool quoted = false;
        while (input.peek() != std::char_traits<char>::eof()) {
            const char ch = static_cast<char>(input.peek());
            if (!quoted && std::isspace(static_cast<unsigned char>(ch))) break;
            input.get();
            if (ch == '"') {
                quoted = !quoted;
                continue;
            }
            if (quoted && ch == '\\') {
                const char peeked = static_cast<char>(input.peek());
                if (peeked == '"' || peeked == '\\') {
                    result += static_cast<char>(input.get());
                    continue;
                }
                // \n and \t: without them a multi-line expectation (the
                // text_area case) cannot be written in a line-based script.
                if (peeked == 'n' || peeked == 't') {
                    input.get();
                    result += (peeked == 'n' ? '\n' : '\t');
                    continue;
                }
            }
            result += ch;
        }
        if (quoted) error = "Unclosed double quote";
        return result;
    }

    std::string rest() {
        if (empty()) return {};
        if (input.peek() != '"') {
            std::string result;
            std::getline(input, result);
            return result;
        }
        auto result = next();
        if (!empty() && error.empty()) error = "Unexpected argument after quoted text";
        return result;
    }
};

// constexpr helper to check if a value is in an array
template<typename T, std::size_t N>
constexpr bool contains(const std::array<T, N> &arr, std::string_view val) {
    for (const auto &item : arr) {
        if (item == val) return true;
    }
    return false;
}

// Command categories for argument parsing
// clang-format off
constexpr std::array<std::string_view, 8> coord_commands = {
    "click", "double_click", "triple_click", "mouse_move", "mouse_down",
    "middle_click", "middle_down", "right_down"
};

constexpr std::array<std::string_view, 19> single_arg_commands = {
    "key", "select_all", "screenshot", "screenshot_fresh",
    "screenshot_presented",
    "expect_screenshot", "arrow",
    "action", "hold", "release", "click_ui",
    "click_text", "click_button", "focus_ui",
    "toggle_checkbox", "expect_focused",
    "right_click_ui", "right_click_text", "expect_draw_calls_below"
};

constexpr std::array<std::string_view, 5> two_arg_commands = {
    "set_slider", "select_dropdown", "expect_slider", "expect_checkbox",
    "expect_window_size"
};

constexpr std::array<std::string_view, 1> three_arg_commands = {
    "expect_input_selection"
};

constexpr std::array<std::string_view, 9> no_arg_commands = {
    "reset_test_state", "reset", "tab", "shift_tab", "enter", "escape",
    "mouse_up", "middle_up", "right_up"
};
// clang-format on

}  // namespace detail

inline std::vector<ParsedCommand> parse_script(const std::string &path) {
    std::vector<ParsedCommand> cmds;
    std::ifstream file(path);
    if (!file.is_open()) return cmds;

    std::string line;
    int line_num = 0;

    while (std::getline(file, line)) {
        line_num++;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t start = line.find_first_not_of(" \t");
        if (start == std::string::npos) continue;
        line = line.substr(start);
        if (line.empty() || line[0] == '#') continue;

        ParsedCommand cmd;
        cmd.line_number = line_num;
        std::istringstream iss(line);
        iss >> cmd.name;

        // `wait_until SECONDS cmd args...` is cmd parsed by its own rules,
        // retried until it passes for up to SECONDS.
        std::string wait_until_error;
        if (cmd.name == "wait_until" || cmd.name == "wait_until_wall") {
            const std::string outer = cmd.name;
            std::string seconds;
            iss >> seconds >> cmd.name;
            try {
                cmd.wait_until_seconds = std::stof(seconds);
            } catch (...) {
            }
            if (outer == "wait_until_wall")
                cmd.wall_seconds = cmd.wait_until_seconds;
            if (cmd.wait_until_seconds <= 0.f || cmd.name == "wait_until" ||
                cmd.name == "wait_until_wall" || cmd.name.empty())
                wait_until_error = outer + " needs SECONDS > 0 then a command";
        }

        detail::ScriptArguments args{iss, {}};

        // Determine command type and parse accordingly
        // Wait times in seconds (assuming ~60fps for frame-based defaults)
        constexpr float frame = 1.0f / 60.0f;

        if (cmd.name == "type") {
            cmd.args.push_back(args.rest());
            cmd.wait_seconds = (cmd.args[0].size() + 2) * frame;
        } else if (cmd.name == "expect_unread_key") {
            cmd.args.push_back(args.next());
            if (key_from_name(cmd.args[0]) == 0 || !args.empty())
                args.error = "expect_unread_key requires one key name";
            cmd.wait_ticks = 3; // let the injected press expire before checking
        } else if (cmd.name == "key" || cmd.name == "select_all") {
            std::string arg = args.next();
            if (cmd.name == "select_all") {
                arg = "CTRL+A";
                cmd.name = "key";
            }
            cmd.args.push_back(arg);
            cmd.wait_seconds = 3 * frame;
        } else if (detail::contains(detail::coord_commands, cmd.name)) {
            std::string x_str = args.next(), y_str = args.next();
            cmd.args.push_back(x_str);
            cmd.args.push_back(y_str);
            cmd.wait_seconds = (cmd.name == "double_click")   ? 6 * frame
                               : (cmd.name == "triple_click") ? 10 * frame
                               : (cmd.name == "mouse_move") ? 1 * frame
                                                            : 2 * frame;
        } else if (cmd.name == "drag" || cmd.name == "drag_to") {
            std::string x1 = args.next(), y1 = args.next();
            std::string x2 = args.next(), y2 = args.next();
            cmd.args.push_back(x1);
            cmd.args.push_back(y1);
            cmd.args.push_back(x2);
            cmd.args.push_back(y2);
            cmd.wait_seconds = (cmd.name == "drag_to") ? 10 * frame : 5 * frame;
        } else if (cmd.name == "resize") {
            std::string w_str = args.next(), h_str = args.next();
            cmd.args.push_back(w_str);
            cmd.args.push_back(h_str);
            cmd.wait_seconds = 5 * frame;
        } else if (cmd.name == "resize_steps") {
            std::string w_str = args.next(), h_str = args.next();
            std::string steps_str = args.next();
            cmd.args.push_back(w_str);
            cmd.args.push_back(h_str);
            cmd.args.push_back(steps_str);
            cmd.wait_seconds = 2 * frame;
        } else if (cmd.name == "wait_resized") {
            std::string w_str = args.next(), h_str = args.next();
            cmd.args.push_back(w_str);
            cmd.args.push_back(h_str);
            cmd.wait_seconds = 1 * frame;
        } else if (cmd.name == "wait") {
            float seconds = 1.0f;
            std::istringstream(args.next()) >> seconds;
            if (seconds <= 0) seconds = 1.0f;
            cmd.args.push_back(std::to_string(seconds));
            cmd.wait_seconds = seconds;
        } else if (cmd.name == "wait_wall") {
            const std::string seconds = args.next();
            try {
                cmd.wall_seconds = std::stof(seconds);
            } catch (...) {
            }
            if (cmd.wall_seconds <= 0.f)
                args.error = "wait_wall needs SECONDS > 0";
            cmd.args.push_back(seconds);
        } else if (cmd.name == "wait_frames") {
            int frames = 1;
            std::istringstream(args.next()) >> frames;
            if (frames <= 0) frames = 1;
            // Frames, not the seconds those frames would take at 60Hz. The
            // host decides its own tick rate, and --time-scale changes dt, so
            // a duration here made the count depend on both.
            cmd.wait_ticks = frames;
        } else if (cmd.name == "validate") {
            const bool quoted = !args.empty() && iss.peek() == '"';
            const std::string rest = args.rest();
            size_t eq = rest.find('=');
            if (eq != std::string::npos) {
                cmd.args.push_back(rest.substr(0, eq));
                std::string value = rest.substr(eq + 1);
                if (!quoted && !value.empty() && value.front() == '"') {
                    std::istringstream value_stream(value);
                    detail::ScriptArguments value_args{value_stream, {}};
                    value = value_args.rest();
                    args.error = value_args.error;
                }
                cmd.args.push_back(std::move(value));
            }
            cmd.wait_seconds = 1 * frame;
        } else if (cmd.name == "expect_text" || cmd.name == "expect_text_i" ||
                   cmd.name == "expect_no_text" || cmd.name == "expect_text_fully_visible" ||
                   cmd.name == "expect_terminal_input" ||
                   cmd.name == "expect_terminal_output_contains") {
            cmd.args.push_back(args.rest());
            cmd.wait_seconds = 1 * frame;
        } else if (cmd.name == "expect_selected_text") {
            std::string name = args.next();
            cmd.args.push_back(name);
            cmd.args.push_back(args.rest());
            cmd.wait_seconds = 1 * frame;
        } else if (cmd.name == "double_click_ui" ||
                   cmd.name == "triple_click_ui" ||
                   cmd.name == "mouse_down_ui" || cmd.name == "mouse_move_ui") {
            // name plus an optional dx dy offset from the element's top left;
            // no offset means its centre.
            std::string name = args.next(), dx = args.next(), dy = args.next();
            cmd.args.push_back(name);
            cmd.args.push_back(dx.empty() ? "center" : dx);
            cmd.args.push_back(dy.empty() ? "center" : dy);
            cmd.wait_seconds = (cmd.name == "triple_click_ui"   ? 12
                                : cmd.name == "double_click_ui" ? 8
                                                                : 2) *
                               frame;
        } else if (cmd.name == "expect_input_text") {
            std::string name = args.next();
            cmd.args.push_back(name);
            cmd.args.push_back(args.rest());
            cmd.wait_seconds = 1 * frame;
        } else if (cmd.name == "screenshot" ||
                   cmd.name == "screenshot_fresh") {
            std::string name = args.next();
            cmd.args.push_back(name);
            cmd.wait_seconds = 1 * frame;
        } else if (cmd.name == "assert_no_overflow") {
            cmd.wait_seconds = 2 * frame;
        } else if (cmd.name == "reset_test_state" || cmd.name == "reset") {
            cmd.name = "reset_test_state";
            cmd.wait_seconds = 2 * frame;
        } else if (detail::contains(detail::no_arg_commands, cmd.name)) {
            cmd.wait_seconds = 2 * frame;
        } else if (cmd.name == "arrow") {
            std::string dir = args.next();
            cmd.args.push_back(dir);
            cmd.wait_seconds = 2 * frame;
        } else if (detail::contains(detail::single_arg_commands, cmd.name)) {
            const bool scoped_ui =
                cmd.name == "click_ui" || cmd.name == "click_text" ||
                cmd.name == "click_button" || cmd.name == "focus_ui" ||
                cmd.name == "toggle_checkbox" || cmd.name == "expect_focused" ||
                cmd.name == "right_click_ui" || cmd.name == "right_click_text";
            if (scoped_ui && !args.empty()) {
                const auto start = static_cast<size_t>(iss.tellg());
                std::vector<std::string> tokens;
                std::vector<size_t> starts;
                const bool starts_quoted = args.input.peek() == '"';
                while (!args.empty()) {
                    starts.push_back(static_cast<size_t>(iss.tellg()));
                    tokens.push_back(args.next());
                }
                std::vector<std::string> scopes;
                while (tokens.size() > 1 &&
                       (tokens.back().starts_with("under=") ||
                        tokens.back().starts_with("in="))) {
                    scopes.push_back(std::move(tokens.back()));
                    tokens.pop_back();
                }
                if (starts_quoted) {
                    for (auto &t : tokens) cmd.args.push_back(std::move(t));
                } else if (!tokens.empty()) {
                    // Free text is literal, including repeated spaces and quotes.
                    const size_t end = scopes.empty() ? line.size() :
                        line.find_last_not_of(" \t", starts[tokens.size()] - 1) + 1;
                    cmd.args.push_back(line.substr(start, end - start));
                }
                for (auto it = scopes.rbegin(); it != scopes.rend(); ++it)
                    cmd.args.push_back(std::move(*it));
            } else if (!args.empty()) {
                cmd.args.push_back(args.rest());
            }
            if (cmd.name == "click_ui" || cmd.name == "click_text" ||
                cmd.name == "click_button" || cmd.name == "right_click_ui" ||
                cmd.name == "right_click_text" ||
                cmd.name == "toggle_checkbox") {
                // simulate_click holds for press_frames=1 and auto-releases on
                // the following frame, so settle needs 1 tick after consumption
                // regardless of --time-scale.
                cmd.wait_ticks = 1;
            } else {
                cmd.wait_seconds = 2 * frame;
            }
        } else if (detail::contains(detail::two_arg_commands, cmd.name) ||
                   detail::contains(detail::three_arg_commands, cmd.name)) {
            const size_t count = detail::contains(detail::two_arg_commands, cmd.name) ? 2 : 3;
            while (cmd.args.size() < count && !args.empty())
                cmd.args.push_back(args.next());
            cmd.wait_seconds = 2 * frame;
        } else {
            while (!args.empty()) cmd.args.push_back(args.next());
            cmd.wait_seconds = 2 * frame;
        }
        cmd.parse_error =
            wait_until_error.empty() ? args.error : wait_until_error;
        if (!cmd.parse_error.empty()) cmd.args.clear();

        cmds.push_back(cmd);
    }
    return cmds;
}

class E2ERunner {
   public:
    static constexpr float DEFAULT_TIMEOUT_SECONDS = 10.0f;

    // The separator the batch loader puts between scripts. Deliberately not a
    // spellable command: it used to be `reset_test_state`, so a script using
    // that legitimately mid-run inserted a phantom boundary and every result
    // after it was attributed to the following script.
    static constexpr const char *kScriptBoundary = "__end_of_script";

    struct ScriptInfo {
        size_t index = 0;
        std::string path;
        std::string name;
    };

    // A snapshot of the running command, for a host HUD or its own timeout
    // message. Dispatch is serial, so there's never more than one to report
    // from the runner's own scripts.
    struct RunningCommandInfo {
        std::string name;
        int line_number = 0;
        std::string progress;
        float elapsed_seconds = 0.f;
        float timeout_seconds = 0.f;
        int frames_alive = 0;
    };

    std::optional<ScriptInfo> current_script() const {
        if (!script_results_.empty()) {
            if (current_script_idx_ >= script_results_.size())
                return std::nullopt;
            const auto &result = script_results_[current_script_idx_];
            return ScriptInfo{current_script_idx_, result.path, result.name};
        }
        if (script_path_.empty()) return std::nullopt;
        return ScriptInfo{0, script_path_,
                          std::filesystem::path(script_path_).stem().string()};
    }

    void load_script(const std::string &path) {
        commands_ = parse_script(path);
        script_path_ = path;
        script_results_.clear();
        discovery_errors_.clear();
        single_skip_reason_.clear();
        scripts_discovered_ = true;
        single_id_.clear();
        single_id_ = test_id(TestKind::E2E,
                             std::filesystem::path(path).stem().string());
        single_unreadable_ = commands_.empty();
        reset();
        test_input::detail::e2e_running = true;
        if (commands_.empty()) {
            log_error("[E2E] {} has no commands or cannot be read", path);
            discovery_errors_.push_back(path +
                                        " has no commands or cannot be read");
            failed_ = true;
            finished_ = true;
        }
        // The manifest goes out now, before anything runs, so a process
        // that dies mid-suite leaves a file that says what it owed.
        refresh_result_files();
    }

    void load_scripts_from_directory(const std::string &dir) {
        commands_.clear();
        script_results_.clear();
        script_path_.clear();
        discovery_errors_.clear();
        single_skip_reason_.clear();
        single_id_.clear();
        scripts_discovered_ = true;
        reset();
        test_input::detail::e2e_running = true;

        std::vector<std::string> scripts;
        std::error_code ec;
        for (const auto &entry : std::filesystem::directory_iterator(dir, ec)) {
            if (entry.path().extension() == ".e2e") {
                scripts.push_back(entry.path().string());
            }
        }
        std::sort(scripts.begin(), scripts.end());
        if (scripts.empty()) {
            log_error("[E2E] no .e2e scripts found in {}", dir);
            discovery_errors_.push_back("no .e2e scripts found in " + dir);
            failed_ = true;
            finished_ = true;
            refresh_result_files();
            return;
        }

        for (const auto &script_path : scripts) {
            std::string script_name =
                std::filesystem::path(script_path).stem().string();
            ScriptResult result;
            result.id = test_id(TestKind::E2E, script_name);
            result.path = script_path;
            result.name = script_name;
            result.expected_to_pass = (script_name.substr(0, 5) != "fail_");

            auto script_cmds = parse_script(script_path);
            if (script_cmds.empty()) {
                // An empty script in a batch used to pass, because its only
                // command was the separator. Discovery is where we know,
                // so discovery is where it fails.
                result.set_status(TestStatus::Error);
                result.error_count = 1;
                result.message = "script has no commands or cannot be read";
                log_error("[E2E] {} has no commands or cannot be read",
                          script_path);
            }
            script_results_.push_back(result);
            for (auto &cmd : script_cmds) {
                if (cmd.name == kScriptBoundary)
                    log_error("{}:{}: '{}' is the runner's internal script "
                              "separator and cannot be used as a command.",
                              script_name, cmd.line_number, kScriptBoundary);
                commands_.push_back(cmd);
            }

            // Close the script off. Scripts may also run `reset_test_state`
            // themselves; that resets input state without ending the script.
            ParsedCommand reset_cmd;
            reset_cmd.name = kScriptBoundary;
            reset_cmd.wait_seconds = 0.033f;  // ~2 frames at 60fps
            commands_.push_back(reset_cmd);
        }

        log_info("[BATCH] Loaded {} scripts with {} commands",
                 script_results_.size(), commands_.size());
        refresh_result_files();
    }

    // ---- The run as a whole: mode, native tests, and skips ----

    // What the caller asked the backend for. configure_runner() sets this
    // from --headless; the host sets the actual mode once the backend says
    // what it really got, because the runner can't see that and echoing the
    // request back would be a lie with good manners. A known mismatch fails
    // the run.
    void set_requested_mode(std::string mode) {
        requested_mode_ = mode.empty() ? "unknown" : std::move(mode);
        refresh_result_files();
    }
    void set_actual_mode(std::string mode) {
        actual_mode_ = mode.empty() ? "unknown" : std::move(mode);
        refresh_result_files();
    }

    // A plain function in the same suite as the scripts: same manifest,
    // same JSON and JUnit, same exit code. Registration problems fail the
    // run instead of quietly dropping a test, which is the whole point of
    // having a manifest.
    bool register_native_test(std::string name, NativeTestFn fn) {
        if (name.empty() || !fn) {
            other_errors_.push_back(
                "native test registration needs a name and a function");
            log_error("[E2E] {}", other_errors_.back());
            refresh_result_files();
            return false;
        }
        const std::string id = "native:" + name;
        for (const auto &native : native_tests_) {
            if (native.result.id != id) continue;
            other_errors_.push_back("native test '" + name +
                                    "' was registered twice");
            log_error("[E2E] {}", other_errors_.back());
            refresh_result_files();
            return false;
        }
        NativeTest native;
        native.result.id = id;
        native.result.kind = TestKind::Native;
        native.result.name = std::move(name);
        native.fn = std::move(fn);
        native_tests_.push_back(std::move(native));
        refresh_result_files();
        return true;
    }

    // Runs every native test that hasn't run yet, in registration order.
    // Exceptions become errors with their message. An abort, a segfault, or
    // a failing assert can't be caught in-process -- nothing here pretends
    // otherwise -- but the manifest was already on disk with this test
    // marked not_run, so the run still reads as unfinished rather than
    // green. Tests that must survive a crash belong in their own process,
    // which is what the parallel runner is for.
    void run_native_tests() {
        for (auto &native : native_tests_) {
            auto &result = native.result;
            if (result.status != TestStatus::NotRun) continue;
            refresh_result_files();
            NativeTestContext context;
            const auto started = std::chrono::steady_clock::now();
            std::string thrown;
            try {
                native.fn(context);
            } catch (const std::exception &error) {
                thrown = std::string("threw std::exception: ") + error.what();
            } catch (...) {
                thrown = "threw something that isn't a std::exception";
            }
            result.duration_seconds =
                std::chrono::duration<double>(std::chrono::steady_clock::now() -
                                              started)
                    .count();
            if (!thrown.empty()) {
                result.set_status(TestStatus::Error);
                result.error_count =
                    static_cast<int>(context.failures().size()) + 1;
                result.message = thrown;
                log_warn("[FAIL] {} ({})", result.name, thrown);
            } else if (!context.failures().empty()) {
                result.set_status(TestStatus::Failed);
                result.error_count =
                    static_cast<int>(context.failures().size());
                for (const auto &failure : context.failures())
                    result.message +=
                        (result.message.empty() ? "" : "; ") + failure;
                log_warn("[FAIL] {} ({})", result.name, result.message);
            } else if (!context.skip_reason().empty()) {
                result.set_status(TestStatus::Skipped);
                result.skip_reason = context.skip_reason();
                result.duration_seconds.reset();
                log_info("[SKIP] {} ({})", result.name, result.skip_reason);
            } else {
                result.set_status(TestStatus::Passed);
                log_info("[PASS] {}", result.name);
            }
        }
        refresh_result_files();
    }

    // Skip a discovered script or a registered native test by id, with the
    // reason the reader will need. Only tests that haven't started: a
    // running script goes through skip_current_script(reason) instead. A
    // typo here fails the run, because silently running a test the caller
    // meant to skip is no better than silently skipping one they didn't.
    bool skip_test(std::string_view id, std::string reason) {
        if (reason.empty()) {
            other_errors_.push_back("skip_test('" + std::string(id) +
                                    "') gave no reason");
            log_error("[E2E] {}", other_errors_.back());
            refresh_result_files();
            return false;
        }
        for (std::size_t i = 0; i < script_results_.size(); ++i) {
            auto &result = script_results_[i];
            if (result.id != id) continue;
            if (result.status != TestStatus::NotRun ||
                (i == current_script_idx_ && current_script_started_)) {
                other_errors_.push_back("test '" + std::string(id) +
                                        "' already started, so it can't be "
                                        "skipped before the run");
                log_error("[E2E] {}", other_errors_.back());
                refresh_result_files();
                return false;
            }
            result.set_status(TestStatus::Skipped);
            result.skip_reason = std::move(reason);
            log_info("[SKIP] {} ({})", result.name, result.skip_reason);
            refresh_result_files();
            return true;
        }
        if (!script_path_.empty() && single_id_ == id &&
            !current_script_started_ && !finished_) {
            single_skip_reason_ = std::move(reason);
            finished_ = true;
            refresh_result_files();
            return true;
        }
        for (auto &native : native_tests_) {
            if (native.result.id != id) continue;
            if (native.result.status != TestStatus::NotRun) break;
            native.result.set_status(TestStatus::Skipped);
            native.result.skip_reason = std::move(reason);
            refresh_result_files();
            return true;
        }
        other_errors_.push_back("skip_test named '" + std::string(id) +
                                "', which discovery never found");
        log_error("[E2E] {}", other_errors_.back());
        refresh_result_files();
        return false;
    }

    std::optional<std::string> expected_unread;

    void fail_unread_presses() {
        for (const auto &label : input_injector::take_unread_presses()) {
            if (expected_unread == label) {
                expected_unread.reset();
                continue;
            }
            failed_ = true;
            current_script_errors_++;
            log_warn("[E2E ERROR] {} (line {}): injected press {} was never "
                     "read by any system",
                     current_script_name(), last_dispatched_line, label);
        }
        if (expected_unread) {
            failed_ = true;
            current_script_errors_++;
            log_warn("[E2E ERROR] {} (line {}): expected {} to expire unread",
                     current_script_name(), last_dispatched_line, *expected_unread);
            expected_unread.reset();
        }
    }

    void reset() {
        // Cancel only what this runner dispatched or adopted, before input
        // is wiped below. A running command keeps steering state outside the
        // injector, and its release is the only thing that knows about it.
        // External pending commands stay put, as they always have here.
        for (auto &e : pending_cmds_) {
            if (!e) continue;
            auto &cmd = e->get<PendingE2ECommand>();
            if (!cmd.is_consumed()) {
                cmd.cancel("runner reset");
                e->cleanup = true;
            }
        }
        expected_unread.reset();
        test_input::reset_all();
        key_release_detail::reset();
        index_ = 0;
        last_dispatched_line = 0;
        wait_time_ = 0.0f;
        wait_ticks_ = 0;
        wall_deadline.reset();
        elapsed_time_ = 0.0f;
        finished_ = false;
        failed_ = false;
        timed_out_ = false;
        draining_pending_ = false;
        current_script_idx_ = 0;
        current_script_errors_ = 0;
        current_script_hard_errors_ = 0;
        current_script_started_ = false;
        current_script_wall_start_.reset();
        single_duration_.reset();
        final_files_written_ = false;
        pending_cmds_.clear();
        reset_command_error_count();
    }

    void set_timeout(float seconds) { timeout_seconds_ = seconds; }
    void set_slow_mode(bool enabled, float delay_seconds = 0.5f) {
        slow_mode_ = enabled;
        slow_delay_ = delay_seconds;
    }
    template <typename F> void set_screenshot_callback(F fn) {
        screenshot_fn_ = as_screenshot_fn(std::move(fn));
    }
    template <typename F> void set_presented_screenshot_callback(F fn) {
        presented_screenshot_fn_ = as_screenshot_fn(std::move(fn));
    }
    void set_reset_callback(std::function<void()> fn) { clear_fn_ = fn; }

    void set_reset_callback(std::function<void(const ScriptInfo &)> fn) {
        clear_with_info_fn = std::move(fn);
    }
    // Setting a path after discovery writes the run as it stands, manifest
    // and all, rather than leaving whatever file was there before.
    void set_results_path(std::string path) {
        results_path_ = std::move(path);
        refresh_result_files();
    }
    void set_junit_path(std::string path) {
        junit_path_ = std::move(path);
        refresh_result_files();
    }
    void set_property_getter(
        std::function<std::string(const std::string &)> fn) {
        property_getter_ = fn;
    }

    /// Call each frame with delta time (preferred)
    void tick(float dt) {
        tick_commands(dt);
        if (finished_ && !final_files_written_) {
            final_files_written_ = true;
            refresh_result_files();
        }
    }

   private:
    void tick_commands(float dt) {
        if (finished_ || commands_.empty()) return;
        advance_past_settled_scripts();
        if (finished_) return;
        if (!current_script_started_) {
            current_script_started_ = true;
            current_script_wall_start_ = std::chrono::steady_clock::now();
        }
        resolve_fresh_screenshots();

        // Handle wait between commands - don't count explicit wait time
        // against the per-script timeout so that `wait 5` doesn't eat into
        // the timeout budget. Don't burn the post-command settle wait while
        // the command itself is still pending (e.g. waiting on a render
        // checkpoint).
        if (wait_ticks_ > 0 || wait_time_ > 0) {
            EntityHelper::get_default_collection().merge_entity_arrays();
            if (!has_pending_commands()) {
                if (wait_ticks_ > 0) {
                    wait_ticks_--;
                    return;
                }
                if (wait_time_ > 0) {
                    wait_time_ -= dt;
                    return;
                }
            }
        }

        fail_unread_presses();

        if (!wall_deadline) elapsed_time_ += dt;
        // Cleanup observes a wall deadline on the next system update. Charge
        // only real time past it, not a full simulated tick for that handoff.
        const float wall_overrun = wall_deadline ? std::max(0.f,
            std::chrono::duration<float>(std::chrono::steady_clock::now() - *wall_deadline).count()) : 0.f;
        if (timeout_seconds_ > 0 && elapsed_time_ + wall_overrun > timeout_seconds_) {
            timed_out_ = true;
            failed_ = true;
            current_script_errors_++;

            std::string script_name = current_script_name();
            log_warn("[TIMEOUT] {} after {:.2f}s (at command index {})",
                     script_name, elapsed_time_, index_);
            // A running command has a handler, so the missing-pack advice
            // below would send the reader the wrong way. Its progress is
            // the useful part.
            if (const auto running = describe_running_commands();
                !running.empty())
                log_warn("  still running: {}", running);
            const std::string stuck = unconsumed_command_names();
            if (!stuck.empty()) {
                log_warn("  nothing consumed: {}. If the active SystemManager "
                         "never got register_all_handlers(), every command on "
                         "it stalls until this timeout.",
                         stuck);
            }

            if (is_batch_mode() &&
                current_script_idx_ < script_results_.size())
                script_results_[current_script_idx_].timed_out = true;

            // In batch mode, skip to the next script instead of aborting
            if (is_batch_mode()) {
                cancel_all_pending_commands("script timed out");
                finalize_current_script();
                skip_to_next_script();
                timed_out_ = false;
                failed_ = false;
                return;
            }

            finalize_current_script();
            cancel_all_pending_commands("script timed out");
            test_input::reset_all();
            key_release_detail::reset();
            finished_ = true;
            return;
        }

        // Wait for all pending commands to resolve before advancing to
        // the next script. This prevents timeouts from one script bleeding
        // into the next script's error count.
        if (draining_pending_ && has_pending_commands()) return;
        draining_pending_ = false;

        if (index_ >= commands_.size()) {
            if (has_pending_commands()) return;
            finalize_current_script();
            finished_ = true;
            return;
        }

        // Let the script's own commands resolve before closing it out,
        // otherwise their errors land in the next script's window.
        const auto &cmd = commands_[index_];
        if (cmd.name == kScriptBoundary && has_pending_commands()) {
            draining_pending_ = true;
            return;
        }

        // Hold dispatch while a command pends, or assertions sample later
        // steps (320 vs 462); merge first, EntityQuery asserts on temp ents.
        EntityHelper::get_default_collection().merge_entity_arrays();
        if (has_pending_commands()) return;

        dispatch_command(cmd);
        EntityHelper::get_default_collection().merge_entity_arrays();
        wait_time_ = cmd.wait_seconds;
        wait_ticks_ = cmd.wait_ticks;
        if (slow_mode_) {
            wait_time_ += slow_delay_;
        }
        index_++;
        // Deliberately no finalize here even at the end of the stream: the
        // command just dispatched has not run yet. The index_ >= size branch
        // above drains it first, which is what makes a single-script run
        // report the failure instead of a false PASS.
    }

   public:
    /// Call each frame assuming 60fps (legacy, prefer tick(dt))
    void tick() { tick(1.0f / 60.0f); }

    bool is_finished() const { return finished_; }
    // Something that ran went red, or the run itself is broken. A test
    // that hasn't run yet isn't a failure here -- hosts poll this mid-suite
    // -- but report().success() and exit_code() want it accounted for.
    bool has_failed() const {
        if (!discovery_errors_.empty() || !other_errors_.empty()) return true;
        // Hosts poll this every frame, so don't build a whole report for it.
        TestRunReport modes;
        modes.requested_mode = requested_mode_;
        modes.actual_mode = actual_mode_;
        if (modes.mode_mismatch()) return true;
        for (const auto &native : native_tests_)
            if (native.result.is_red()) return true;
        if (!script_results_.empty()) {
            for (const auto &sr : script_results_)
                if (sr.is_red()) return true;
            return false;
        }
        if (!single_skip_reason_.empty()) return false;
        // Single-script mode has no ScriptResult for finalize to tally into,
        // so ask the handlers directly -- otherwise a failed assertion here
        // exits 0.
        return failed_ || get_command_error_count() > 0;
    }
    bool has_timed_out() const { return timed_out_; }
    bool needs_render() const {
        for (const auto &e : pending_cmds_) {
            if (!e) continue;
            const auto &cmd = e->get<PendingE2ECommand>();
            if (!cmd.is_consumed() && cmd.is("screenshot_fresh")) return true;
        }
        return false;
    }
    /// True when the next tick will still sit inside a plain `wait` with no
    /// command pending, so nothing reads this frame's render. Hosts can skip
    /// rendering those frames; the last frame of each wait reports false.
    bool is_idle_waiting() const {
        if (needs_render()) return false;
        if (index_ == 0 || index_ > commands_.size()) return false;
        if (commands_[index_ - 1].name != "wait") return false;
        if (wait_time_ <= 0) return false;
        return !has_pending_commands();
    }
    bool has_commands() const { return !commands_.empty(); }
    size_t pending_command_count() const {
        size_t n = 0;
        for (const auto &e : pending_cmds_)
            if (e && !e->get<PendingE2ECommand>().is_consumed()) n++;
        return n;
    }
    std::optional<RunningCommandInfo> running_command() const {
        for (const auto &e : pending_cmds_) {
            if (!e) continue;
            const auto &cmd = e->get<PendingE2ECommand>();
            if (!cmd.is_running()) continue;
            return RunningCommandInfo{cmd.name,
                                      cmd.line_number,
                                      cmd.last_progress,
                                      cmd.running_elapsed_seconds,
                                      cmd.running_timeout_seconds,
                                      cmd.frames_alive};
        }
        return std::nullopt;
    }
    float elapsed_time() const { return elapsed_time_; }

    // Every test the run accounts for, scripts in discovery order and then
    // native tests in registration order.
    std::vector<ScriptResult> results() const {
        std::vector<ScriptResult> all = script_results_;
        if (all.empty() && !script_path_.empty())
            all.push_back(single_result());
        for (const auto &native : native_tests_) all.push_back(native.result);
        return all;
    }

    TestRunReport report() const {
        TestRunReport run;
        run.requested_mode = requested_mode_;
        run.actual_mode = actual_mode_;
        run.tests = results();
        run.run_errors = discovery_errors_;
        run.run_errors.insert(run.run_errors.end(), other_errors_.begin(),
                              other_errors_.end());
        // A native-only runner has no script side to wait for. Anything
        // that loaded scripts wants them finished, and is_complete() wants
        // the native tests run too, whichever order the host chose.
        run.finished =
            scripts_discovered_ ? finished_ : !native_tests_.empty();
        return run;
    }

    // 0 only when the run finished, found something to run, ran in the
    // mode it was asked for, and nothing went red. Tests that never ran
    // count against it, which has_failed() deliberately doesn't do.
    int exit_code() const { return report().exit_code(); }

    bool write_results_json(const std::string &path) const {
        return write_test_results_json(path, report());
    }
    bool write_results_junit(const std::string &path) const {
        return write_test_results_junit(path, report());
    }

    void print_results() const {
        if (!results_path_.empty()) write_results_json(results_path_);
        if (!junit_path_.empty()) write_results_junit(junit_path_);
        const TestRunReport run = report();
        if (is_batch_mode() || !native_tests_.empty()) {
            log_info("============================================");
            log_info("          E2E Batch Test Summary            ");
            log_info("============================================");
            log_info("Scripts run:    {}", run.tests.size());
            log_info("Scripts passed: {}", run.count(TestStatus::Passed));
            log_info("Scripts failed: {}",
                     run.count(TestStatus::Failed) +
                         run.count(TestStatus::Error) +
                         run.count(TestStatus::TimedOut));
            if (run.count(TestStatus::Skipped) > 0)
                log_info("Tests skipped:  {}", run.count(TestStatus::Skipped));
            if (run.count(TestStatus::NotRun) > 0)
                log_warn("Tests not run:  {}", run.count(TestStatus::NotRun));
            bool listed = false;
            for (const auto &test : run.tests) {
                if (!test.is_red() && test.status != TestStatus::NotRun)
                    continue;
                if (!listed) {
                    log_info("--------------------------------------------");
                    log_warn("Failed scripts:");
                    listed = true;
                }
                log_warn("  {} ({} error{})", test.name, test.error_count,
                         test.error_count == 1 ? "" : "s");
            }
            for (const auto &error : run.run_errors)
                log_warn("  {}", error);
            log_info("============================================");
            return;
        }

        if (timed_out_)
            log_warn("[TIMEOUT] after {:.2f} seconds", elapsed_time_);
        for (const auto &r : run.tests) {
            if (r.status == TestStatus::Skipped)
                log_info("[SKIP] {} ({})", r.name, r.skip_reason);
            else if (r.passed)
                log_info("[PASS] {}", r.name);
            else
                log_warn("[FAIL] {} ({} error{})", r.name, r.error_count,
                         r.error_count == 1 ? "" : "s");
        }
        log_info("E2E finished in {:.2f} seconds", elapsed_time_);
    }

    bool is_batch_mode() const { return !script_results_.empty(); }

    // Ends the running script and tallies what it did so far. Callers that
    // mean "this one can't run here" want the reason-taking overload below,
    // which reports a skip instead of a pass built from no errors yet.
    void skip_current_script() {
        cancel_all_pending_commands("script skipped");
        finalize_current_script();
        wait_time_ = 0.f;
        wait_ticks_ = 0;
        wall_deadline.reset();
        skip_to_next_script();
    }

    void skip_current_script(std::string reason) {
        if (reason.empty()) reason = "skipped by the caller";
        cancel_all_pending_commands("script skipped");
        // Errors the script already earned still count; a skip isn't a way
        // to take them back.
        if (!script_results_.empty() &&
            current_script_idx_ < script_results_.size() &&
            script_results_[current_script_idx_].status ==
                TestStatus::NotRun &&
            current_script_errors_ + get_command_error_count() == 0) {
            auto &result = script_results_[current_script_idx_];
            result.set_status(TestStatus::Skipped);
            result.skip_reason = reason;
            log_info("[SKIP] {} ({})", result.name, reason);
        } else if (script_results_.empty() && !script_path_.empty() &&
                   !finished_ &&
                   current_script_errors_ + get_command_error_count() == 0) {
            single_skip_reason_ = reason;
            finished_ = true;
            refresh_result_files();
            return;
        } else {
            finalize_current_script();
        }
        wait_time_ = 0.f;
        wait_ticks_ = 0;
        wall_deadline.reset();
        skip_to_next_script();
        refresh_result_files();
    }

    // Backward compatibility aliases
    bool isFinished() const { return is_finished(); }
    bool hasFailed() const { return has_failed(); }
    bool hasCommands() const { return has_commands(); }
    void printResults() const { print_results(); }

   private:
    void dispatch_command(const ParsedCommand &cmd) {
        last_dispatched_line = cmd.line_number;
        wall_deadline.reset();
        if (!cmd.parse_error.empty()) {
            log_warn("[E2E ERROR] {}:{}: {}: {}", current_script_name(),
                     cmd.line_number, cmd.name, cmd.parse_error);
            failed_ = true;
            current_script_errors_++;
            // A script that wouldn't parse never got to assert anything,
            // so it reports as an error rather than a failure.
            current_script_hard_errors_++;
            return;
        }
        if (cmd.wall_seconds > 0.f)
            wall_deadline = detail::wall_deadline_after(cmd.wall_seconds);
        auto &entity = EntityHelper::createEntity();
        auto &pending = entity.addComponent<PendingE2ECommand>();
        pending_cmds_.push_back(EntityHelper::getEntityAsSharedPtr(entity));
        pending.name = cmd.name;
        if (cmd.name == "expect_unread_key") {
            pending.name = "key";
            expected_unread = "key '" + key_to_name(key_from_name(cmd.args[0])) + "'";
        }
        pending.args = cmd.args;
        pending.line_number = cmd.line_number;
        pending.wait_until_seconds = cmd.wait_until_seconds;
        pending.retry_budget = cmd.wait_until_seconds;
        pending.wall_deadline = wall_deadline;
        pending.seen_render =
            static_cast<long long>(VisibleTextRegistry::instance().generation());

        // Handle validate specially since it needs property_getter
        if (cmd.name == "validate" && property_getter_ &&
            cmd.args.size() >= 2) {
            std::string actual = property_getter_(cmd.args[0]);
            if (actual == cmd.args[1]) {
                pending.consume();
            } else {
                log_warn(
                    "[E2E ERROR] validate (line {}): Expected {}={}, got "
                    "{}",
                    cmd.line_number, cmd.args[0], cmd.args[1], actual);
                failed_ = true;
                current_script_errors_++;
                pending.consume();  // Mark as handled (failed validation is
                                    // still "consumed")
            }
        }

        // Handle screenshot if callback set
        if (cmd.name == "screenshot" && screenshot_fn_ && !cmd.args.empty())
            take_screenshot(screenshot_fn_, pending);
        if (cmd.name == "screenshot_fresh") {
            if (cmd.args.empty() || cmd.args[0].empty())
                pending.fail("screenshot_fresh requires a name");
            else if (!screenshot_fn_ && !presented_screenshot_fn_)
                pending.fail("screenshot_fresh: no screenshot callback "
                             "registered");
        }
        if (cmd.name == "screenshot_presented" && !cmd.args.empty()) {
            if (!presented_screenshot_fn_)
                pending.fail("screenshot_presented: no presented-frame "
                             "screenshot callback registered");
            else
                take_screenshot(presented_screenshot_fn_, pending);
        }

        // End of a script in a batch run.
        if (cmd.name == kScriptBoundary) {
            finalize_current_script();
            pending.consume();
            notify_reset_callbacks();
            test_input::reset_all();
            key_release_detail::reset();
            VisibleTextRegistry::instance().clear();
            current_script_idx_++;
            begin_script_state();
        }
    }

    void resolve_fresh_screenshots() {
        const long long gen = static_cast<long long>(
            VisibleTextRegistry::instance().generation());
        for (auto &e : pending_cmds_) {
            if (!e) continue;
            auto &cmd = e->get<PendingE2ECommand>();
            if (cmd.is_consumed() || !cmd.is("screenshot_fresh")) continue;
            if (cmd.seen_render < 0) {
                cmd.seen_render = gen;
                continue;
            }
            if (cmd.seen_render == gen) continue;
            const ScreenshotFn &fn = presented_screenshot_fn_
                                         ? presented_screenshot_fn_
                                         : screenshot_fn_;
            if (!fn)
                cmd.fail("screenshot_fresh: no screenshot callback "
                         "registered");
            else
                take_screenshot(fn, cmd);
        }
    }

    void prune_pending_cmds() const {
        auto &list = pending_cmds_;
        list.erase(std::remove_if(list.begin(), list.end(),
                                 [](const EntityType &e) {
                                     return !e || e->get<PendingE2ECommand>().is_consumed();
                                 }),
                   list.end());
    }

    void adopt_external_pending() const {
        auto pending =
            EntityQuery().whereHasComponent<PendingE2ECommand>().gen();
        for (const Entity &e : pending) {
            auto sp = EntityHelper::getEntityAsSharedPtr(e);
            if (std::find(pending_cmds_.begin(), pending_cmds_.end(), sp) ==
                pending_cmds_.end())
                pending_cmds_.push_back(sp);
        }
    }

    bool has_pending_commands() const {
        prune_pending_cmds();
        if (pending_cmds_.empty()) {
            adopt_external_pending();
            prune_pending_cmds();
        }
        return !pending_cmds_.empty();
    }

    void cancel_all_pending_commands(const std::string &reason) {
        adopt_external_pending();
        for (auto &e : pending_cmds_) {
            if (!e) continue;
            auto &cmd = e->get<PendingE2ECommand>();
            if (!cmd.is_consumed()) {
                cmd.cancel(reason);
                e->cleanup = true;
            }
        }
        pending_cmds_.clear();
    }

    std::string describe_running_commands() const {
        adopt_external_pending();
        std::string out;
        for (const auto &e : pending_cmds_) {
            if (!e) continue;
            const auto &cmd = e->get<PendingE2ECommand>();
            if (!cmd.is_running()) continue;
            if (!out.empty()) out += ", ";
            out += std::format(
                "'{}' (line {}, {:.2f}s{}, {} frames{})", cmd.name,
                cmd.line_number, cmd.running_elapsed_seconds,
                cmd.running_timeout_seconds > 0.f
                    ? std::format(" of {}s", cmd.running_timeout_seconds)
                    : std::string{},
                cmd.frames_alive,
                cmd.last_progress.empty()
                    ? std::string{}
                    : std::format(": {}", cmd.last_progress));
        }
        return out;
    }

    // Commands sitting unconsumed right now, running ones aside. The runner
    // blocks on these, so at a timeout they are usually the reason -- and the
    // message that would say so lives in register_unknown_handler, which is
    // part of the pack you forgot to register.
    std::string unconsumed_command_names() const {
        adopt_external_pending();
        std::string names;
        for (const auto &e : pending_cmds_) {
            if (!e) continue;
            const auto &cmd = e->get<PendingE2ECommand>();
            if (cmd.is_consumed() || cmd.is_running()) continue;
            if (!names.empty()) names += ", ";
            names += cmd.name;
        }
        return names;
    }

    std::string current_script_name() const {
        if (!script_results_.empty() &&
            current_script_idx_ < script_results_.size())
            return script_results_[current_script_idx_].name;
        return script_path_.empty() ? "(unknown)" : script_path_;
    }

    void notify_reset_callbacks() {
        if (clear_fn_) clear_fn_();
        if (!clear_with_info_fn) return;
        if (script_results_.empty()) return;
        const size_t next_index = current_script_idx_ + 1;
        if (next_index >= script_results_.size()) return;
        const auto &next = script_results_[next_index];
        clear_with_info_fn(ScriptInfo{next_index, next.path, next.name});
    }

    void skip_to_next_script() {
        test_input::reset_all();
        key_release_detail::reset();
        while (index_ < commands_.size()) {
            if (commands_[index_].name == kScriptBoundary) {
                VisibleTextRegistry::instance().clear();
                notify_reset_callbacks();
                current_script_idx_++;
                begin_script_state();
                draining_pending_ = false;
                index_++;
                return;
            }
            index_++;
        }
        finished_ = true;
    }

    void begin_script_state() {
        current_script_errors_ = 0;
        current_script_hard_errors_ = 0;
        current_script_started_ = false;
        current_script_wall_start_.reset();
        elapsed_time_ = 0.0f;
    }

    // Scripts that were settled before they started -- skipped by the
    // caller, or empty at discovery -- keep their place in the command
    // stream so the other scripts' boundaries still line up, and the tick
    // steps over them without dispatching anything.
    void advance_past_settled_scripts() {
        while (current_script_idx_ < script_results_.size() &&
               script_results_[current_script_idx_].status !=
                   TestStatus::NotRun &&
               !current_script_started_) {
            const std::size_t before = index_;
            skip_to_next_script();
            if (finished_ || index_ == before) return;
        }
        if (!script_results_.empty() &&
            current_script_idx_ >= script_results_.size())
            finished_ = true;
    }

    std::string test_id(TestKind kind, const std::string &name) const {
        const std::string base =
            std::string(test_kind_name(kind)) + ":" + name;
        std::string id = base;
        for (int suffix = 2;; ++suffix) {
            bool taken = single_id_ == id;
            for (const auto &result : script_results_)
                taken = taken || result.id == id;
            for (const auto &native : native_tests_)
                taken = taken || native.result.id == id;
            if (!taken) return id;
            id = base + "#" + std::to_string(suffix);
        }
    }

    void refresh_result_files() const {
        if (results_path_.empty() && junit_path_.empty()) return;
        if (!scripts_discovered_ && native_tests_.empty()) return;
        if (!results_path_.empty()) write_results_json(results_path_);
        if (!junit_path_.empty()) write_results_junit(junit_path_);
    }

    std::optional<double> script_wall_seconds() const {
        if (!current_script_wall_start_) return std::nullopt;
        return std::chrono::duration<double>(
                   std::chrono::steady_clock::now() -
                   *current_script_wall_start_)
            .count();
    }

    ScriptResult single_result() const {
        ScriptResult single;
        single.id = single_id_;
        single.path = script_path_;
        single.name = std::filesystem::path(script_path_).stem().string();
        single.error_count =
            current_script_errors_ + get_command_error_count();
        if (!single_skip_reason_.empty()) {
            single.set_status(TestStatus::Skipped);
            single.skip_reason = single_skip_reason_;
            single.error_count = 0;
            return single;
        }
        if (single_unreadable_) {
            single.set_status(TestStatus::Error);
            single.error_count = 1;
            single.message = "script has no commands or cannot be read";
            return single;
        }
        if (!finished_) return single;  // no result yet
        single.duration_seconds = single_duration_;
        if (timed_out_) {
            single.set_status(TestStatus::TimedOut);
            single.message = "timed out";
        } else if (current_script_hard_errors_ > 0) {
            single.set_status(TestStatus::Error);
            single.message = std::format(
                "{} command(s) wouldn't parse", current_script_hard_errors_);
        } else if (failed_ || single.error_count > 0) {
            single.set_status(TestStatus::Failed);
            if (single.error_count == 0) single.error_count = 1;
            single.message = std::format("{} error{}", single.error_count,
                                         single.error_count == 1 ? "" : "s");
        } else {
            single.set_status(TestStatus::Passed);
        }
        return single;
    }

    void finalize_current_script() {
        if (script_results_.empty() ||
            current_script_idx_ >= script_results_.size()) {
            if (!single_duration_) single_duration_ = script_wall_seconds();
            return;
        }
        auto &result = script_results_[current_script_idx_];
        if (result.status != TestStatus::NotRun) return;

        // Sync with command handler error count (from
        // E2ECommandCleanupSystem)
        int command_errors = get_command_error_count();
        current_script_errors_ += command_errors;
        reset_command_error_count();

        result.error_count = current_script_errors_;
        result.duration_seconds = script_wall_seconds();
        const bool was_timed_out = result.timed_out;
        if (was_timed_out) {
            // A hang isn't the failure a fail_ script promised, so it
            // doesn't get to pass as one.
            result.set_status(TestStatus::TimedOut);
            result.message = "timed out";
        } else if (current_script_hard_errors_ > 0) {
            result.set_status(TestStatus::Error);
            result.message = std::format(
                "{} command(s) wouldn't parse", current_script_hard_errors_);
        } else if (current_script_errors_ == 0 && result.expected_to_pass) {
            result.set_status(TestStatus::Passed);
        } else if (current_script_errors_ == 0) {
            result.set_status(TestStatus::Failed);
            result.error_count = 1;
            result.message = "expected to fail, but it passed";
        } else if (result.expected_to_pass) {
            result.set_status(TestStatus::Failed);
            result.message = std::format("{} error{}", result.error_count,
                                         result.error_count == 1 ? "" : "s");
        } else {
            result.set_status(TestStatus::Passed);
            result.message = std::format("failed as expected ({} error{})",
                                         result.error_count,
                                         result.error_count == 1 ? "" : "s");
        }

        if (result.passed)
            log_info("[PASS] {}", result.name);
        else
            log_warn("[FAIL] {}", result.name);
    }

    std::vector<ParsedCommand> commands_;
    mutable std::vector<EntityType> pending_cmds_;
    std::string script_path_;
    std::size_t index_ = 0;
    float wait_time_ = 0.0f;         // Seconds remaining before next command
    int wait_ticks_ = 0;             // Ticks remaining, for wait_frames
    std::optional<std::chrono::steady_clock::time_point> wall_deadline;
    float elapsed_time_ = 0.0f;      // Total elapsed time
    float timeout_seconds_ = 10.0f;  // Default 10 second timeout
    bool slow_mode_ = false;   // Add delay between commands for visibility
    float slow_delay_ = 0.5f;  // Delay in seconds when slow mode is on
    bool draining_pending_ =
        false;  // Waiting for pending commands before next script
    bool finished_ = false;
    bool failed_ = false;
    bool timed_out_ = false;

    std::vector<ScriptResult> script_results_;
    std::size_t current_script_idx_ = 0;
    int current_script_errors_ = 0;
    int current_script_hard_errors_ = 0;
    bool current_script_started_ = false;
    std::optional<std::chrono::steady_clock::time_point>
        current_script_wall_start_;
    int last_dispatched_line = 0;

    struct NativeTest {
        ScriptResult result;
        NativeTestFn fn;
    };
    std::vector<NativeTest> native_tests_;
    std::string requested_mode_ = "unknown";
    std::string actual_mode_ = "unknown";
    // Discovery errors belong to the last load; the others -- a duplicate
    // registration, a skip that named nothing -- belong to the runner, so
    // loading scripts after registering tests doesn't forgive them.
    std::vector<std::string> discovery_errors_;
    std::vector<std::string> other_errors_;
    bool scripts_discovered_ = false;
    bool final_files_written_ = false;
    std::string single_id_;
    std::string single_skip_reason_;
    bool single_unreadable_ = false;
    std::optional<double> single_duration_;

    ScreenshotFn screenshot_fn_;
    ScreenshotFn presented_screenshot_fn_;
    std::string results_path_;
    std::string junit_path_;
    std::function<void()> clear_fn_;
    std::function<void(const ScriptInfo &)> clear_with_info_fn;
    std::function<std::string(const std::string &)> property_getter_;
};

}  // namespace testing
}  // namespace afterhours
