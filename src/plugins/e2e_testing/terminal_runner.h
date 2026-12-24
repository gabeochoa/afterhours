#pragma once

// Run an E2E script from the in-game terminal, in the window you are
// already looking at. Developers restart a game into a test harness to
// replay one script, or they do not replay it at all.
//
// Opt-in bridge: the terminal does not know what a script is and the runner
// does not know what a console is until a game includes this. Level
// switching stays the game's, through on_script: the headers arrive parsed,
// spawn location included, and returning false refuses the run.

#include "../terminal/console.h"
#include "runner.h"
#include "script_headers.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <functional>
#include <string>
#include <vector>

namespace afterhours::testing {

struct TerminalTestConfig {
    std::filesystem::path script_dir = "tests";
    // Before a script loads. Switch level, apply flags, or refuse.
    std::function<bool(const ScriptHeaders &, const std::filesystem::path &)>
        on_script;
    // One fixed step. Empty ticks the runner alone, which is only useful
    // when handlers live in a manager the host already ticks every frame;
    // a game with E2EApp passes its tick here.
    std::function<void(float)> tick;
    float default_speed = 1.f;
    float default_timeout_seconds = 10.f;
};

class TerminalTestRunner {
 public:
    TerminalTestRunner(terminal::Console &console, E2ERunner &runner,
                       TerminalTestConfig config = {})
        : console_(console), runner_(runner), config_(std::move(config)),
          speed_(config_.default_speed > 0 ? config_.default_speed : 1.f) {}

    bool running() const { return active_ && !runner_.is_finished(); }
    float speed() const { return speed_; }
    const std::string &current() const { return current_; }

    std::vector<std::string> script_names() const {
        std::vector<std::string> names;
        std::error_code ec;
        for (const auto &entry :
             std::filesystem::recursive_directory_iterator(config_.script_dir, ec)) {
            if (entry.path().extension() != ".e2e") continue;
            auto rel = std::filesystem::relative(entry.path(), config_.script_dir, ec);
            rel.replace_extension("");
            names.push_back(rel.string());
        }
        std::sort(names.begin(), names.end());
        return names;
    }

    terminal::Result start(const std::string &name, float speed = 0) {
        // A name from the terminal is a name, not a path out of the folder.
        const std::filesystem::path asked(name);
        if (name.empty() || asked.is_absolute() ||
            std::any_of(asked.begin(), asked.end(),
                        [](const auto &part) { return part == ".."; }))
            return {"e2e: '" + name + "' is not a script name", false};
        std::filesystem::path path = config_.script_dir / asked;
        if (path.extension() != ".e2e") path += ".e2e";
        if (!std::filesystem::is_regular_file(path))
            return {"e2e: no script '" + name + "' in " +
                        config_.script_dir.string() + " (e2e list)",
                    false};
        const ScriptHeaders headers = parse_script_headers(path.string());
        if (!headers.errors.empty())
            return {"e2e: " + headers.errors.front(), false};
        if (config_.on_script && !config_.on_script(headers, path))
            return {"e2e: the game refused '" + name + "'", false};
        // Always, or the last script's timeout quietly governs this one.
        runner_.set_timeout(headers.timeout_seconds.value_or(
            config_.default_timeout_seconds));
        if (speed > 0) speed_ = speed;
        runner_.load_script(path.string());
        current_ = name;
        active_ = true;
        announced_ = false;
        credit_ = 0;
        std::string where = headers.spawn_location.empty()
                                ? ""
                                : " at " + headers.spawn_location;
        return {std::format("e2e: running {}{} at {:g}x", name, where, speed_)};
    }

    terminal::Result stop() {
        if (!running()) return {"e2e: nothing running", false};
        runner_.skip_current_script();
        active_ = false;
        return {"e2e: stopped " + current_};
    }

    std::string status() const {
        if (!active_) return "e2e: idle";
        if (runner_.is_finished())
            return std::format("e2e: {} {}", current_,
                               runner_.has_failed() ? "FAILED" : "passed");
        std::string text =
            std::format("e2e: running {} at {:g}x, {:.1f}s of script time",
                        current_, speed_, runner_.elapsed_time());
        if (const auto running = runner_.running_command())
            text += std::format(" ({} line {} {})", running->name,
                                running->line_number, running->progress);
        return text;
    }

    // Once a frame from the host loop, after the console drains. Speed is
    // steps of the same dt, not a bigger dt: a script at 10x should see the
    // physics a script at 1x sees, ten times as often.
    void update(float dt) {
        if (!active_) return;
        credit_ += speed_;
        while (credit_ >= 1.f && !runner_.is_finished()) {
            credit_ -= 1.f;
            if (config_.tick)
                config_.tick(dt);
            else
                runner_.tick(dt);
        }
        if (runner_.is_finished() && !announced_) {
            announced_ = true;
            console_.print({status(), !runner_.has_failed()});
        }
    }

    bool register_commands() {
        return console_.add_command(terminal::Command{
            "e2e",
            "Run an E2E script here: e2e <name> [speed], list, stop, status, "
            "speed <n>",
            [this](terminal::Arguments args) { return command(args); },
            {},
            [this](const terminal::CompletionRequest &request) {
                if (request.argument_index != 0) return std::vector<std::string>{};
                auto names = script_names();
                names.insert(names.end(), {"list", "stop", "status", "speed"});
                return names;
            },
            "e2e <name> [speed] | list | stop | status | speed <n>",
            {}});
    }

 private:
    terminal::Result command(terminal::Arguments args) {
        if (args.empty()) return {status()};
        const std::string &word = args[0];
        if (word == "list") {
            const auto names = script_names();
            if (names.empty())
                return {"e2e: no scripts in " + config_.script_dir.string(), false};
            std::string text;
            for (const auto &name : names) text += (text.empty() ? "" : "\n") + name;
            return {text};
        }
        if (word == "stop") return stop();
        if (word == "status") return {status()};
        if (word == "speed") {
            const auto value = args.get<float>(1);
            if (!value || *value <= 0) return {"Usage: e2e speed <n>", false};
            speed_ = *value;
            return {std::format("e2e: {:g}x", speed_)};
        }
        float speed = 0;
        if (args.size() > 1) {
            const auto value = args.get<float>(1);
            if (!value || *value <= 0)
                return {"e2e: speed must be a positive number", false};
            speed = *value;
        }
        return start(word, speed);
    }

    terminal::Console &console_;
    E2ERunner &runner_;
    TerminalTestConfig config_;
    float speed_ = 1.f;
    float credit_ = 0;
    bool active_ = false;
    bool announced_ = false;
    std::string current_;
};

// Register a bridge the game owns; it must outlive the console commands.
inline bool register_e2e_commands(TerminalTestRunner &bridge) {
    return bridge.register_commands();
}

} // namespace afterhours::testing
