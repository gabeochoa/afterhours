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
#include <map>
#include <set>
#include <sstream>
#include <string_view>

#include "../../logging.h"
#include "command_handlers.h"

namespace afterhours {
namespace testing {

struct ScriptResult {
    std::string name;
    std::string path;
    bool expected_to_pass = true;
    bool passed = true;
    int error_count = 0;
    int validation_failures = 0;
    bool timed_out = false;
};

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
            // 0 is a script saying "no frame", and dispatch treats it as
            // the no-op it is. It used to cost a frame anyway.
            if (frames < 0) frames = 1;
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
        reset();
        test_input::detail::e2e_running = true;
        if (commands_.empty()) {
            log_error("[E2E] {} has no commands or cannot be read", path);
            failed_ = true;
            finished_ = true;
        }
    }

    void load_scripts_from_directory(const std::string &dir) {
        commands_.clear();
        script_results_.clear();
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
            failed_ = true;
            finished_ = true;
            return;
        }

        for (const auto &script_path : scripts) {
            std::string script_name =
                std::filesystem::path(script_path).stem().string();
            ScriptResult result;
            result.path = script_path;
            result.name = script_name;
            result.expected_to_pass = (script_name.substr(0, 5) != "fail_");
            script_results_.push_back(result);

            auto script_cmds = parse_script(script_path);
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
        pending_cmds_.clear();
        reset_command_error_count();
    }

    void set_timeout(float seconds) { timeout_seconds_ = seconds; }
    void set_slow_mode(bool enabled, float delay_seconds = 0.5f) {
        slow_mode_ = enabled;
        slow_delay_ = delay_seconds;
    }
    // -- Several commands in one frame ----------------------------------
    //
    // Dispatch used to be one command per tick whatever the command was, so
    // a script's floor was its command count in full update passes plus a
    // settle frame apiece. Three kinds, and only the first two ever share a
    // tick, each only with its own kind:
    //
    //   Check    a retrying read of state a previous frame built. Adjacent
    //            checks dispatch together and settle once. They may all
    //            pend: each retries on its own budget, dispatch holds
    //            while any does, and cleanup times each out by name. The
    //            library's own list is in dispatch_kind() and is positive
    //            reads only -- expect_no_text / expect_no_ui / absent are
    //            barriers, because absence at an earlier frame is a weaker
    //            claim than absence after the check before it settled.
    //   Instant  a host knob run synchronously by the runner, in script
    //            order, so a later knob reads what an earlier one wrote.
    //            This is the ordered half, and it is synchronous on
    //            purpose: handlers are systems, a system runs over every
    //            pending entity, and two system commands dispatched
    //            together run in registration order, not script order.
    //            Nothing that needs layout, a render, or a retry belongs
    //            here; asking to retry is a failure naming the command.
    //   Barrier  everything else: input, clicks, waits, screenshots,
    //            dumps, wait_until, running commands, unknown names, and
    //            the script boundary.
    //
    // A check run and an instant run never share a tick either: a knob that
    // just changed host state is exactly what a check must not read around.
    // Slow mode turns all of it off, since its point is watching one
    // command at a time.
    using InstantHandler = std::function<void(PendingE2ECommand &)>;
    void register_instant_command(std::string name, InstantHandler fn) {
        instant_handlers_[std::move(name)] = std::move(fn);
    }
    // A host check implemented as a handler system. The promise being made:
    // it reads state a previous frame built, mutates nothing a neighbouring
    // check can see, and retries (retry/retry_with/expect) rather than
    // failing on a state that has not landed yet.
    void declare_check_command(std::string name) {
        declared_checks_.insert(std::move(name));
    }
    void set_batch_dispatch(bool enabled, std::size_t max_per_tick = 64) {
        batch_dispatch_ = enabled;
        max_batch_ = max_per_tick == 0 ? 1 : max_per_tick;
    }
    // How many ticks dispatched more than one command, and the most any
    // tick dispatched. A host measuring its suite should not have to infer
    // whether this did anything from wall clock.
    std::size_t batched_ticks() const { return batched_ticks_; }
    std::size_t largest_batch() const { return largest_batch_; }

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
    void set_results_path(std::string path) { results_path_ = std::move(path); }
    void set_property_getter(
        std::function<std::string(const std::string &)> fn) {
        property_getter_ = fn;
    }

    /// Call each frame with delta time (preferred)
    void tick(float dt) {
        if (finished_ || commands_.empty()) return;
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

        // One barrier, or one run of same-kind checks or instants. The
        // settle is the run's longest, paid once: a check that owed a frame
        // still gets it before whatever follows, it just does not owe one
        // per neighbour.
        const DispatchKind kind = dispatch_kind(cmd);
        std::size_t dispatched = 0;
        wait_time_ = 0.0f;
        wait_ticks_ = 0;
        while (index_ < commands_.size()) {
            const ParsedCommand &next = commands_[index_];
            if (dispatched > 0 &&
                (kind == DispatchKind::Barrier ||
                 dispatched >= max_batch_ || dispatch_kind(next) != kind))
                break;
            if (kind == DispatchKind::Instant)
                run_instant(next);
            else
                dispatch_command(next);
            wait_time_ = std::max(wait_time_, next.wait_seconds);
            wait_ticks_ = std::max(wait_ticks_, next.wait_ticks);
            index_++;
            dispatched++;
        }
        EntityHelper::get_default_collection().merge_entity_arrays();
        if (slow_mode_) {
            wait_time_ += slow_delay_;
        }
        if (dispatched > 1) batched_ticks_++;
        largest_batch_ = std::max(largest_batch_, dispatched);
        // Deliberately no finalize here even at the end of the stream: the
        // command just dispatched has not run yet. The index_ >= size branch
        // above drains it first, which is what makes a single-script run
        // report the failure instead of a false PASS.
    }

    /// Call each frame assuming 60fps (legacy, prefer tick(dt))
    void tick() { tick(1.0f / 60.0f); }

    bool is_finished() const { return finished_; }
    bool has_failed() const {
        if (!script_results_.empty()) {
            for (const auto &sr : script_results_) {
                if (!sr.passed) return true;
            }
            return false;
        }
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

    std::vector<ScriptResult> results() const {
        if (is_batch_mode()) return script_results_;
        if (script_path_.empty()) return {};
        ScriptResult single;
        single.path = script_path_;
        single.name = std::filesystem::path(script_path_).stem().string();
        single.passed = !has_failed();
        single.error_count = current_script_errors_ + get_command_error_count();
        single.timed_out = timed_out_;
        return {single};
    }

    bool write_results_json(const std::string &path) const {
        const auto quote = [](const std::string &text) {
            std::string out = "\"";
            for (char c : text) {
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
        const auto records = results();
        int passed = 0;
        std::string scripts;
        for (const auto &r : records) {
            passed += r.passed ? 1 : 0;
            scripts += std::format(
                "{}\n    {{\"name\": {}, \"path\": {}, \"passed\": {}, "
                "\"expected_to_pass\": {}, \"errors\": {}, \"timed_out\": {}}}",
                scripts.empty() ? "" : ",", quote(r.name), quote(r.path),
                r.passed, r.expected_to_pass, r.error_count, r.timed_out);
        }
        const std::string json = std::format(
            "{{\n  \"scripts\": [{}\n  ],\n  \"run\": {},\n  \"passed\": {},\n"
            "  \"failed\": {},\n  \"success\": {},\n  \"complete\": true\n}}\n",
            scripts, records.size(), passed,
            static_cast<int>(records.size()) - passed, !has_failed());

        const std::string tmp = path + ".tmp";
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            out << json;
            if (!out.flush()) {
                log_error("[E2E] cannot write results to {}", tmp);
                return false;
            }
        }
        std::error_code ec;
        std::filesystem::rename(tmp, path, ec);
        if (ec) {
            log_error("[E2E] cannot move results into {}: {}", path,
                      ec.message());
            return false;
        }
        return true;
    }

    void print_results() const {
        if (!results_path_.empty()) write_results_json(results_path_);
        if (!script_results_.empty()) {
            log_info("============================================");
            log_info("          E2E Batch Test Summary            ");
            log_info("============================================");

            int passed = 0, failed_count = 0;
            std::vector<const ScriptResult *> failures;
            for (const auto &sr : script_results_) {
                if (sr.passed) {
                    passed++;
                } else {
                    failed_count++;
                    failures.push_back(&sr);
                }
            }

            log_info("Scripts run:    {}", script_results_.size());
            log_info("Scripts passed: {}", passed);
            log_info("Scripts failed: {}", failed_count);

            if (!failures.empty()) {
                log_info("--------------------------------------------");
                log_warn("Failed scripts:");
                for (const auto *sr : failures) {
                    log_warn("  {} ({} error{})", sr->name, sr->error_count,
                             sr->error_count == 1 ? "" : "s");
                }
            }
            log_info("============================================");
            return;
        }

        if (timed_out_)
            log_warn("[TIMEOUT] after {:.2f} seconds", elapsed_time_);
        for (const auto &r : results()) {
            if (r.passed)
                log_info("[PASS] {}", r.name);
            else
                log_warn("[FAIL] {} ({} error{})", r.name, r.error_count,
                         r.error_count == 1 ? "" : "s");
        }
        log_info("E2E finished in {:.2f} seconds", elapsed_time_);
    }

    bool is_batch_mode() const { return !script_results_.empty(); }

    void skip_current_script() {
        cancel_all_pending_commands("script skipped");
        finalize_current_script();
        wait_time_ = 0.f;
        wait_ticks_ = 0;
        wall_deadline.reset();
        skip_to_next_script();
    }

    // Backward compatibility aliases
    bool isFinished() const { return is_finished(); }
    bool hasFailed() const { return has_failed(); }
    bool hasCommands() const { return has_commands(); }
    void printResults() const { print_results(); }

   private:
    enum class DispatchKind { Barrier, Check, Instant };

    DispatchKind dispatch_kind(const ParsedCommand &cmd) const {
        if (!batch_dispatch_ || slow_mode_ || !cmd.parse_error.empty() ||
            cmd.wait_until_seconds > 0.f || cmd.wall_seconds > 0.f ||
            cmd.name == kScriptBoundary)
            return DispatchKind::Barrier;
        if (instant_handlers_.contains(cmd.name) ||
            (cmd.name == "wait_frames" && cmd.wait_ticks == 0) ||
            (cmd.name == "validate" && property_getter_ &&
             cmd.args.size() >= 2))
            return DispatchKind::Instant;
        // The library's positive retrying reads. Every one either waits for
        // a render checkpoint or retries with its mismatch, and none writes
        // state a neighbour reads. Not here, deliberately: expect_no_text,
        // expect_no_ui, expect_no_focus and assert_ui_text absent (absence
        // earlier is weaker), assert_no_overflow / assert_within_parents (they fail on the first\n        // fresh render rather than retrying), expect_screenshot and the dumps (pixels and
        // output order), expect_unread_key, and every audio/terminal/3D
        // check, whose handlers live in packs this header cannot see run.
        static constexpr std::array<std::string_view, 16> checks = {
            "expect_text", "expect_text_i", "expect_text_fully_visible",
            "assert_ui", "assert_ui_text", "expect_point_in",
            "expect_focused",
            "expect_hovered", "expect_checkbox", "expect_slider",
            "expect_accessible", "expect_input_text",
            "expect_input_selection", "expect_selected_text",
            "expect_clipboard", "expect_window_size"};
        const bool absent =
            cmd.name == "assert_ui_text" &&
            std::find(cmd.args.begin(), cmd.args.end(), "absent") !=
                cmd.args.end();
        if (!absent && (detail::contains(checks, cmd.name) ||
                        declared_checks_.contains(cmd.name)))
            return DispatchKind::Check;
        return DispatchKind::Barrier;
    }

    void run_instant(const ParsedCommand &cmd) {
        last_dispatched_line = cmd.line_number;
        if (cmd.name == "wait_frames") return;  // wait_frames 0
        if (cmd.name == "validate" && !instant_handlers_.contains(cmd.name)) {
            dispatch_command(cmd);  // already synchronous, and consumed
            return;
        }
        PendingE2ECommand pending;
        pending.name = cmd.name;
        pending.args = cmd.args;
        pending.line_number = cmd.line_number;
        instant_handlers_.at(cmd.name)(pending);
        if (pending.is_running() || pending.is_retry()) {
            // The trait was the whole contract. Say so in the script's
            // terms rather than dropping the retry on the floor.
            pending.fail(std::format(
                "'{}' is registered instant and asked for another frame; "
                "instant commands finish in the tick they dispatch in, so "
                "this one wants a handler system",
                cmd.name));
        }
        if (!pending.is_consumed()) pending.consume();
        if (!pending.succeeded()) {
            failed_ = true;
            current_script_errors_++;
            log_warn("[E2E ERROR] {} (line {}): {}", cmd.name, cmd.line_number,
                     pending.error_message);
        }
    }

    void dispatch_command(const ParsedCommand &cmd) {
        last_dispatched_line = cmd.line_number;
        wall_deadline.reset();
        if (!cmd.parse_error.empty()) {
            log_warn("[E2E ERROR] {}:{}: {}: {}", current_script_name(),
                     cmd.line_number, cmd.name, cmd.parse_error);
            failed_ = true;
            current_script_errors_++;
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
            current_script_errors_ = 0;
            elapsed_time_ = 0.0f;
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
                current_script_errors_ = 0;
                elapsed_time_ = 0.0f;
                draining_pending_ = false;
                index_++;
                return;
            }
            index_++;
        }
        finished_ = true;
    }

    void finalize_current_script() {
        if (script_results_.empty() ||
            current_script_idx_ >= script_results_.size())
            return;

        // Sync with command handler error count (from
        // E2ECommandCleanupSystem)
        int command_errors = get_command_error_count();
        current_script_errors_ += command_errors;
        reset_command_error_count();

        auto &result = script_results_[current_script_idx_];
        result.error_count = current_script_errors_;
        bool actually_passed = (current_script_errors_ == 0);

        result.passed = (result.expected_to_pass == actually_passed);

        if (result.passed) {
            log_info("[PASS] {}", result.name);
        } else {
            log_warn("[FAIL] {}", result.name);
        }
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
    int last_dispatched_line = 0;

    ScreenshotFn screenshot_fn_;
    ScreenshotFn presented_screenshot_fn_;
    std::string results_path_;
    std::function<void()> clear_fn_;
    std::function<void(const ScriptInfo &)> clear_with_info_fn;
    std::function<std::string(const std::string &)> property_getter_;
    std::map<std::string, InstantHandler> instant_handlers_;
    std::set<std::string> declared_checks_;
    bool batch_dispatch_ = true;
    std::size_t max_batch_ = 64;
    std::size_t batched_ticks_ = 0;
    std::size_t largest_batch_ = 0;
};

}  // namespace testing
}  // namespace afterhours
