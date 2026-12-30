#pragma once

#include <cmath>
#include <concepts>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>

#include "../../core/system.h"
#include "../../logging.h"
#include "pending_command.h"

namespace afterhours {
namespace testing {

// One command, as a game registers it with register_command and as a plugin
// adds it with PluginContext::add_e2e_command. The handler owns the verdict:
// consume(), fail(), expect()/retry_with(), or start_running().
using E2ECommandHandler = std::function<void(PendingE2ECommand &)>;

namespace detail {

template <typename... Args, typename Fn>
E2ECommandHandler typed_e2e_command(std::string name, Fn fn) {
    return [name, fn = std::move(fn)](PendingE2ECommand &cmd) mutable {
        constexpr size_t arity = sizeof...(Args);
        if (cmd.args.size() != arity) {
            cmd.fail(std::format("{} takes {} argument{}, got {}", name, arity,
                                 arity == 1 ? "" : "s", cmd.args.size()));
            return;
        }
        [&]<size_t... I>(std::index_sequence<I...>) {
            std::tuple<std::optional<Args>...> parsed{
                cmd.template maybe_arg_as<Args>(I)...};
            size_t bad = arity;
            ((bad = (bad == arity && !std::get<I>(parsed)) ? I : bad), ...);
            if (bad != arity) {
                cmd.fail(std::format("{}: cannot parse argument {} '{}'", name,
                                     bad + 1, cmd.arg(bad)));
                return;
            }
            fn(cmd, std::move(*std::get<I>(parsed))...);
        }(std::index_sequence_for<Args...>{});
    };
}

}  // namespace detail

struct HandleNamedCommand : System<PendingE2ECommand> {
    using Fn = E2ECommandHandler;
    std::string name;
    Fn fn;
    HandleNamedCommand(std::string n, Fn f)
        : name(std::move(n)), fn(std::move(f)) {}
    bool warned_shadowed = false;
    void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
        if (!cmd.is(name)) return;
        if (!cmd.is_consumed()) {
            fn(cmd);
            return;
        }
        // The runner may have cancelled it this frame, after this handler
        // ran it for a while. That isn't shadowing.
        if (cmd.was_cancelled() || warned_shadowed) return;
        warned_shadowed = true;
        log_warn("[E2E] '{}' was consumed by a handler that runs before the "
                 "register_command for it, so yours never ran. A built-in may "
                 "now own this name; call register_command before "
                 "register_builtin_handlers to keep it.",
                 name);
    }
};

inline void register_command(SystemManager &sm, std::string name,
                             E2ECommandHandler fn) {
    sm.register_update_system(
        std::make_unique<HandleNamedCommand>(std::move(name), std::move(fn)));
}

template <typename... Args, typename Fn>
    requires(sizeof...(Args) > 0 &&
             std::invocable<Fn &, PendingE2ECommand &, Args...>)
inline void register_command(SystemManager &sm, std::string name, Fn fn) {
    register_command(sm, name,
                     detail::typed_e2e_command<Args...>(name, std::move(fn)));
}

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
            if (!cmd.has_args(2)) {
                cmd.fail("Usage: " + name + " MIN MAX");
                return;
            }
            float lo = cmd.arg_as<float>(0);
            float hi = cmd.arg_as<float>(1);
            float v = g();
            if (v < lo || v > hi) {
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
            if (!cmd.has_args(1)) {
                cmd.fail("Usage: " + name + " EXPECTED [TOLERANCE]");
                return;
            }
            float expected = cmd.arg_as<float>(0);
            float tol = cmd.has_args(2) ? cmd.arg_as<float>(1) : default_tol;
            if (std::fabs(g() - expected) > tol) {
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

// The commands plugins added at install, on the collection they installed
// into -- not on a SystemManager. E2EApp ticks its own handler manager before
// the game frame, so a handler system in the game's manager would lose to its
// unknown-command check; a table the dispatcher reads live does not care
// which manager a plugin installed into, or whether it installed before or
// after the handlers were registered.
struct PluginE2ECommands : BaseComponent {
    struct Entry {
        std::string owner;
        E2ECommandHandler fn;
    };
    std::unordered_map<std::string, Entry> commands;

    void add(std::string name, std::string_view owner, E2ECommandHandler fn) {
        const auto it = commands.find(name);
        if (it != commands.end() && it->second.owner != owner) {
            log_warn("[E2E] '{}' was already registered by {}, so the command "
                     "from {} was ignored; the first registration wins.",
                     name, describe(it->second.owner), describe(owner));
            return;
        }
        // Same owner again is a reinstall: the new handler wins.
        commands[std::move(name)] = {std::string(owner), std::move(fn)};
    }

    static std::string_view describe(std::string_view owner) {
        return owner.empty() ? "the game" : owner;
    }
};

struct HandlePluginE2ECommands : System<PendingE2ECommand> {
    std::set<std::string> warned_shadowed;

    void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
        // The runner puts commands in the default collection, so that is
        // where a plugin's commands have to be.
        EntityCollection &collection = EntityHelper::get_default_collection();
        if (!collection.has_singleton<PluginE2ECommands>()) return;
        const auto &commands =
            collection.get_singleton_cmp_enforce<PluginE2ECommands>().commands;
        const auto it = commands.find(cmd.name);
        if (it == commands.end()) return;
        if (!cmd.is_consumed()) {
            const E2ECommandHandler fn = it->second.fn;
            fn(cmd);
            return;
        }
        if (cmd.was_cancelled() || !warned_shadowed.insert(cmd.name).second)
            return;
        log_warn("[E2E] '{}' was consumed by a handler that runs before the "
                 "plugin commands, so the command from {} never ran.",
                 cmd.name, PluginE2ECommands::describe(it->second.owner));
    }
};

// register_builtin_handlers already calls this. It is here for a host that
// wires its own handlers up, and a second call on one manager does nothing,
// so a running plugin command is never steered twice in a frame.
inline void register_plugin_commands(SystemManager &sm) {
    for (const auto &system : sm.update_systems_)
        if (dynamic_cast<HandlePluginE2ECommands *>(system.get())) return;
    sm.register_update_system(std::make_unique<HandlePluginE2ECommands>());
}

}  // namespace testing
}  // namespace afterhours
