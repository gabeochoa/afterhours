#pragma once

#include <cmath>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>

#include "pending_command.h"

namespace afterhours {
namespace testing {
namespace state_commands {

struct StateSource {
    std::function<std::string()> get;
    std::function<void(const std::string &)> set;
};

inline std::map<std::string, StateSource> &states() {
    static std::map<std::string, StateSource> s;
    return s;
}

inline void clear_states() { states().clear(); }

inline void register_state(std::string name, std::function<std::string()> get,
                           std::function<void(const std::string &)> set) {
    states()[std::move(name)] = StateSource{std::move(get), std::move(set)};
}

inline void register_state(std::string name, std::function<std::string()> get) {
    states()[std::move(name)] = StateSource{std::move(get), nullptr};
}

namespace detail {
// Whole string or nothing: stod alone reads "7abc" as 7, which turns a typo
// in a script into a passing assertion.
inline std::optional<double> parse_number(const std::string &v) {
    if (v.empty()) return std::nullopt;
    size_t used = 0;
    double out = 0;
    try {
        out = std::stod(v, &used);
    } catch (...) {
        return std::nullopt;
    }
    if (used != v.size() || !std::isfinite(out)) return std::nullopt;
    return out;
}

inline std::optional<std::string> numeric_operator(const std::string &raw) {
    static const std::map<std::string, std::string> OPS = {
        {"gt", "gt"}, {">", "gt"},   {"lt", "lt"}, {"<", "lt"},
        {"gte", "gte"}, {">=", "gte"}, {"lte", "lte"}, {"<=", "lte"},
        {"eq", "eq"}, {"==", "eq"},  {"=", "eq"},  {"ne", "ne"},
        {"!=", "ne"}, {"near", "near"}};
    const auto it = OPS.find(raw);
    return it == OPS.end() ? std::nullopt : std::optional(it->second);
}
}  // namespace detail

inline void register_state_int(std::string name, std::function<int()> get,
                               std::function<void(int)> set) {
    states()[std::move(name)] = StateSource{
        [get = std::move(get)] { return std::to_string(get()); },
        [set = std::move(set)](const std::string &v) {
            size_t used = 0;
            const int out = std::stoi(v, &used);
            if (used != v.size())
                throw std::invalid_argument(v + " is not an integer");
            set(out);
        }};
}

inline void register_state_float(std::string name, std::function<float()> get) {
    states()[std::move(name)] = StateSource{
        [get = std::move(get)] { return std::format("{}", get()); }, nullptr};
}

inline void register_state_float(std::string name, std::function<float()> get,
                                 std::function<void(float)> set) {
    states()[std::move(name)] = StateSource{
        [get = std::move(get)] { return std::format("{}", get()); },
        [set = std::move(set)](const std::string &v) {
            const auto out = detail::parse_number(v);
            if (!out) throw std::invalid_argument(v + " is not a number");
            set(static_cast<float>(*out));
        }};
}

inline std::string known_names() {
    std::string out;
    for (const auto &kv : states()) {
        if (!out.empty()) out += ", ";
        out += kv.first;
    }
    return out;
}

struct HandleExpectStateCommand : System<PendingE2ECommand> {
    void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
        if (cmd.is_consumed() || !cmd.is("expect_state")) return;
        if (!cmd.has_args(2)) {
            cmd.fail("expect_state requires: <name> <value>");
            return;
        }
        const std::string &name = cmd.args[0];
        auto it = states().find(name);
        if (it == states().end()) {
            cmd.fail(std::format("expect_state: unknown state '{}' (registered: {})",
                                 name, known_names()));
            return;
        }
        const std::string got = it->second.get();
        if (cmd.args.size() == 2) {
            cmd.expect(got == cmd.args[1],
                       std::format("expect_state: state '{}' is '{}', expected '{}'",
                                   name, got, cmd.args[1]));
            return;
        }
        const auto op = detail::numeric_operator(cmd.args[1]);
        if (!op) {
            cmd.fail(std::format(
                "expect_state: '{}' is not an operator (gt lt gte lte eq ne near, "
                "or > < >= <= == !=); the two-argument form compares strings",
                cmd.args[1]));
            return;
        }
        const bool near = *op == "near";
        if (cmd.args.size() != (near ? 4u : 3u)) {
            cmd.fail(near ? "expect_state requires: <name> near <value> <tolerance>"
                          : "expect_state requires: <name> <operator> <value>");
            return;
        }
        const auto expected = detail::parse_number(cmd.args[2]);
        const auto tolerance =
            near ? detail::parse_number(cmd.args[3]) : std::optional(0.0);
        if (!expected) {
            cmd.fail(std::format("expect_state: '{}' is not a number", cmd.args[2]));
            return;
        }
        if (!tolerance || *tolerance < 0) {
            cmd.fail(std::format("expect_state: tolerance '{}' is not a "
                                 "non-negative number",
                                 cmd.args[3]));
            return;
        }
        const auto actual = detail::parse_number(got);
        if (!actual) {
            // Retry rather than fail: a state backed by an entity that isn't
            // there yet reads "", and it may exist next frame. The timeout
            // still quotes this message, so a menu name never reads as 0.
            cmd.retry_with(std::format(
                "expect_state: state '{}' is '{}', which is not a number", name, got));
            return;
        }
        const bool ok = *op == "gt"    ? *actual > *expected
                        : *op == "lt"  ? *actual < *expected
                        : *op == "gte" ? *actual >= *expected
                        : *op == "lte" ? *actual <= *expected
                        : *op == "eq"  ? *actual == *expected
                        : *op == "ne"  ? *actual != *expected
                                       : std::abs(*actual - *expected) <= *tolerance;
        cmd.expect(ok, near ? std::format("expect_state: state '{}' is '{}', expected "
                                          "near {} +/-{}",
                                          name, got, cmd.args[2], cmd.args[3])
                            : std::format("expect_state: state '{}' is '{}', expected "
                                          "{} {}",
                                          name, got, *op, cmd.args[2]));
    }
};

struct HandleSetStateCommand : System<PendingE2ECommand> {
    void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
        if (cmd.is_consumed() || !cmd.is("set_state")) return;
        if (!cmd.has_args(2)) {
            cmd.fail("set_state requires: <name> <value>");
            return;
        }
        const std::string &name = cmd.args[0];
        auto it = states().find(name);
        if (it == states().end()) {
            cmd.fail(std::format("set_state: unknown state '{}' (registered: {})",
                                 name, known_names()));
            return;
        }
        if (!it->second.set) {
            cmd.fail(std::format("set_state: state '{}' is read-only (no setter registered)", name));
            return;
        }
        try {
            it->second.set(cmd.args[1]);
        } catch (const std::exception &e) {
            cmd.fail(std::format("set_state: state '{}' refused '{}' ({})", name,
                                 cmd.args[1], e.what()));
            return;
        }
        cmd.consume();
    }
};

inline void register_state_commands(SystemManager &sm) {
    sm.register_update_system(std::make_unique<HandleExpectStateCommand>());
    sm.register_update_system(std::make_unique<HandleSetStateCommand>());
}

}  // namespace state_commands
}  // namespace testing
}  // namespace afterhours
