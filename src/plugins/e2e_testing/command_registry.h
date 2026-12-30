#pragma once

#include <cmath>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

#include "../../core/system.h"
#include "pending_command.h"

namespace afterhours {
namespace testing {

class CommandRegistry : public System<PendingE2ECommand> {
   public:
    using Handler = std::function<void(PendingE2ECommand&, float)>;

    void on(const std::string& name, std::function<void()> fn) {
        handlers_[name] = [f = std::move(fn)](PendingE2ECommand& cmd, float) {
            f();
            cmd.consume();
        };
    }

    void on_cmd(const std::string& name, Handler fn) {
        handlers_[name] = std::move(fn);
    }

    void on_args(const std::string& name, size_t min_args,
                 const std::string& usage,
                 std::function<void(PendingE2ECommand&)> fn) {
        handlers_[name] = [min_args, usage, f = std::move(fn)](
                              PendingE2ECommand& cmd, float) {
            if (!cmd.has_args(min_args)) {
                cmd.fail("Usage: " + usage);
                return;
            }
            f(cmd);
            // One-shot handlers get consumed for free. A handler that started
            // running keeps the command until it finishes or times out.
            if (!cmd.is_consumed() && !cmd.is_running()) cmd.consume();
        };
    }

    void expect_range(const std::string& name, std::function<float()> getter,
                      const std::string& label = "") {
        handlers_[name] = [name, g = std::move(getter), label](
                              PendingE2ECommand& cmd, float) {
            const auto lo = cmd.maybe_arg_as<float>(0);
            const auto hi = cmd.maybe_arg_as<float>(1);
            if (!lo || !hi || !std::isfinite(*lo) || !std::isfinite(*hi) ||
                *lo > *hi) {
                cmd.fail("Usage: " + name + " MIN MAX");
                return;
            }
            float v = g();
            if (!(v >= *lo && v <= *hi)) {
                std::string what = label.empty() ? name : label;
                cmd.fail(what + " out of range");
                return;
            }
            cmd.consume();
        };
    }

    void expect_near(const std::string& name, std::function<float()> getter,
                     float default_tol = 0.05f) {
        handlers_[name] = [name, g = std::move(getter), default_tol](
                              PendingE2ECommand& cmd, float) {
            const auto expected = cmd.maybe_arg_as<float>(0);
            const auto tol = cmd.has_args(2) ? cmd.maybe_arg_as<float>(1)
                                             : std::optional<float>(default_tol);
            if (!expected || !tol || !std::isfinite(*expected) ||
                !std::isfinite(*tol) || *tol < 0.f) {
                cmd.fail("Usage: " + name + " EXPECTED [TOLERANCE]");
                return;
            }
            if (!(std::fabs(g() - *expected) <= *tol)) {
                cmd.fail(name + " mismatch");
                return;
            }
            cmd.consume();
        };
    }

    size_t size() const { return handlers_.size(); }

    void for_each_with(Entity&, PendingE2ECommand& cmd, float dt) override {
        if (cmd.is_consumed()) return;
        auto it = handlers_.find(cmd.name);
        if (it == handlers_.end()) return;
        it->second(cmd, dt);
    }

   private:
    std::unordered_map<std::string, Handler> handlers_;
};

}  // namespace testing
}  // namespace afterhours
