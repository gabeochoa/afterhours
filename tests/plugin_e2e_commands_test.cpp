// A plugin's e2e commands, added at install and run by whoever ticks the
// handlers. The case that shaped the design is the first one: E2EApp creates
// its own handler manager and registers the unknown-command check before the
// game has installed anything, then ticks it before the game frame. A handler
// system in the game's manager would never see the command.

#define AFTER_HOURS_ENABLE_E2E_TESTING

#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <vector>

#include <afterhours/src/plugins/e2e_testing/app.h>
#include <afterhours/src/plugins/time_of_day.h>

using namespace afterhours;
using namespace afterhours::testing;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const std::string &what) {
    checks++;
    if (!cond) {
        failures++;
        std::printf("  FAIL: %s\n", what.c_str());
    }
}

static std::string captured_log;

static size_t count_of(const std::string &needle) {
    size_t count = 0;
    for (size_t pos = captured_log.find(needle); pos != std::string::npos;
         pos = captured_log.find(needle, pos + 1))
        count++;
    return count;
}

struct WeatherState : BaseComponent {
    float wind = 0.f;
    int starts = 0;
    int steers = 0;
    int releases = 0;
};

static WeatherState *weather() {
    return EntityHelper::has_singleton<WeatherState>()
               ? EntityHelper::get_singleton_cmp<WeatherState>()
               : nullptr;
}

struct WeatherPlugin {
    float step = 1.f;

    void install(PluginContext &ctx) const {
        ctx.ensure_singleton<WeatherState>();
        ctx.add_e2e_command<float>(
            "set_wind", [](PendingE2ECommand &cmd, float wind) {
                weather()->wind = wind;
                cmd.consume();
            });
        ctx.add_e2e_command("expect_wind", [](PendingE2ECommand &cmd) {
            const float want = cmd.arg_as<float>(0);
            cmd.expect(weather()->wind == want,
                       std::format("wind is {}, expected {}", weather()->wind,
                                   want));
        });
        // Config by value: the plugin struct itself is a temporary.
        ctx.add_e2e_command("step_wind", [step = step](PendingE2ECommand &cmd) {
            weather()->wind = step;
            cmd.consume();
        });
        ctx.add_e2e_command("hold_wind", [](PendingE2ECommand &cmd) {
            WeatherState *state = weather();
            state->steers++;
            if (cmd.start_running(5.f, [] { weather()->releases++; }))
                state->starts++;
            if (state->steers >= 3) cmd.consume();
        });
    }
};

struct RivalWeatherPlugin {
    void install(PluginContext &ctx) const {
        ctx.add_e2e_command("set_wind", [](PendingE2ECommand &cmd) {
            weather()->wind = 99.f;
            cmd.consume();
        });
    }
};

struct AnimationThiefPlugin {
    void install(PluginContext &ctx) const {
        ctx.add_e2e_command("disable_animations",
                            [](PendingE2ECommand &cmd) { cmd.consume(); });
    }
};

struct Fixture {
    EntityCollection collection;
    SystemManager game;
    SystemManager handlers;

    Fixture() { EntityHelper::set_default_collection(&collection); }
    ~Fixture() { EntityHelper::set_default_collection(nullptr); }

    void wire_handlers() {
        register_builtin_handlers(handlers);
        register_unknown_handler(handlers);
        register_cleanup(handlers);
    }

    PendingE2ECommand &run(std::string name, std::vector<std::string> args = {},
                           float dt = 0.1f) {
        collection.cleanup();
        auto &cmd = collection.createEntity().addComponent<PendingE2ECommand>();
        cmd.name = std::move(name);
        cmd.args = std::move(args);
        collection.merge_entity_arrays();
        tick(dt);
        return cmd;
    }

    void tick(float dt = 0.1f) {
        handlers.tick(EntityHelper::get_entities_for_mod(), dt);
    }
};

int main() {
    // The real app, a real script, and a plugin installed after the handlers
    // and into another manager. Paused, so the hour a script sets is the hour
    // it reads back whichever manager ticks first.
    {
        Fixture f;
        const auto script = std::filesystem::temp_directory_path() /
                            "plugin_e2e_commands_test.e2e";
        std::ofstream(script) << "set_time 14:30\n"
                                 "expect_time 14.5 0.01\n"
                                 "set_timescale 4\n"
                                 "set_time 23:54\n"
                                 "expect_time 0 0.2\n";
        std::string path = script.string();
        char a0[] = "game", a1[] = "--test-script";
        char *argv[] = {a0, a1, path.data()};
        auto app = E2EApp::create(3, argv);
        check(app != nullptr, "a script makes an app");
        PluginContext(f.game, f.collection)
            .use(TimeOfDayPlugin{.hour = 9.f, .paused = true});
        for (int i = 0; app && i < 120 && !app->finished(); i++) {
            app->tick(1.f / 60.f);
            f.game.tick(EntityHelper::get_entities_for_mod(), 1.f / 60.f);
            f.collection.cleanup();
        }
        check(app && app->finished(), "the script finishes");
        check(app && app->finish() == 0,
              "E2EApp runs a late-installed plugin's commands");
        TimeOfDay *clock = EntityHelper::get_singleton_cmp<TimeOfDay>();
        check(clock && clock->timescale == 4.f, "set_timescale landed");
        check(clock && clock->hour > 23.8f && clock->hour < 24.f,
              "set_time landed");
        std::filesystem::remove(script);
    }

    // Installed first, handlers after, and the commands a script would send
    // one at a time.
    {
        Fixture f;
        PluginContext(f.game, f.collection)
            .use(TimeOfDayPlugin{.hour = 9.f, .paused = true});
        f.wire_handlers();
        check(f.run("set_time", {"14:30"}).succeeded(), "set_time takes HH:MM");
        check(f.run("expect_time", {"14.5", "0.01"}).succeeded(),
              "expect_time matches");
        PendingE2ECommand &wrong = f.run("expect_time", {"9", "0.1"});
        check(!wrong.is_consumed() &&
                  wrong.last_mismatch.find("14.50") != std::string::npos,
              "a wrong expect_time retries with both times named");
        EntityHelper::get_singleton_cmp<TimeOfDay>()->set_hour(9.f);
        f.tick();
        check(wrong.is_consumed() && wrong.succeeded(),
              "and passes once the time lands");
        check(!f.run("set_time", {"dusk"}).succeeded(), "set_time refuses words");
        check(!f.run("set_time").succeeded(), "set_time needs its argument");
        check(f.run("set_timescale", {"4"}).succeeded(), "set_timescale");
        PendingE2ECommand &bad = f.run("set_timescale", {"fast"});
        check(bad.error_message == "set_timescale: cannot parse argument 1 'fast'",
              "a typed plugin argument fails the way register_command does");
        PendingE2ECommand &many = f.run("set_timescale", {"4", "5"});
        check(many.error_message == "set_timescale takes 1 argument, got 2",
              "and so does its arity");
    }

    // Retry, running, and a dispatcher registered twice.
    {
        Fixture f;
        register_builtin_handlers(f.handlers);
        register_plugin_commands(f.handlers);
        register_unknown_handler(f.handlers);
        register_cleanup(f.handlers);
        PluginContext(f.game, f.collection).use(WeatherPlugin{});
        check(f.run("set_wind", {"3"}).succeeded(), "typed plugin command");
        PendingE2ECommand &miss = f.run("expect_wind", {"4"});
        check(!miss.is_consumed(),
              "a plugin check retries instead of failing");
        check(miss.last_mismatch == "wind is 3, expected 4",
              "with the mismatch it reported");
        weather()->wind = 4.f;
        f.tick();
        check(miss.is_consumed() && miss.succeeded(), "then passes");

        PendingE2ECommand &hold = f.run("hold_wind");
        check(hold.is_running(), "a plugin command can run");
        f.tick();
        f.tick();
        check(hold.is_consumed() && hold.succeeded(), "and finish");
        check(weather()->starts == 1 && weather()->steers == 3 &&
                  weather()->releases == 1,
              "steered once a frame, released once");
    }

    // Names: a reinstall replaces its own, a rival is refused by name, the
    // builtins keep theirs, and a game handler in front of the builtins can
    // still take a plugin's.
    {
        const auto previous = log_sink_fn;
        log_sink_fn = [](const char *, const char *message) {
            captured_log += message;
        };
        Fixture f;
        f.wire_handlers();
        PluginContext ctx(f.game, f.collection);
        ctx.use(WeatherPlugin{.step = 1.f});
        check(f.run("step_wind").succeeded() && weather()->wind == 1.f,
              "the first install");
        ctx.use(WeatherPlugin{.step = 2.f});
        check(f.run("step_wind").succeeded() && weather()->wind == 2.f,
              "installing the same plugin again replaces its handlers");
        captured_log.clear();
        ctx.use(RivalWeatherPlugin{});
        check(captured_log.find("'set_wind' was already registered by") !=
                      std::string::npos &&
                  captured_log.find("WeatherPlugin") != std::string::npos &&
                  captured_log.find("RivalWeatherPlugin") != std::string::npos,
              "a name two plugins want says who both are");
        check(f.run("set_wind", {"5"}).succeeded() && weather()->wind == 5.f,
              "and the first registration wins");
        log_sink_fn = previous;
    }
    {
        const auto previous = log_sink_fn;
        captured_log.clear();
        log_sink_fn = [](const char *, const char *message) {
            captured_log += message;
        };
        Fixture f;
        f.wire_handlers();
        PluginContext(f.game, f.collection).use(AnimationThiefPlugin{});
        check(f.run("disable_animations").succeeded(),
              "a builtin name still runs the builtin");
        f.run("disable_animations");
        check(count_of("'disable_animations' was consumed by a handler") == 1,
              "and the plugin is told once that its command never ran");
        animation::set_instant(false);
        log_sink_fn = previous;
    }
    {
        Fixture f;
        bool ours = false;
        register_command(f.handlers, "set_wind",
                         [&](PendingE2ECommand &cmd) {
                             ours = true;
                             cmd.consume();
                         });
        f.wire_handlers();
        PluginContext(f.game, f.collection).use(WeatherPlugin{});
        check(f.run("set_wind", {"3"}).succeeded() && ours &&
                  weather()->wind == 0.f,
              "a game handler before the builtins takes a plugin's name");
    }

    // The table is the collection's, so a plugin installed in one does not
    // leak into another, and a script asking anyway is told why.
    {
        Fixture installed;
        PluginContext(installed.game, installed.collection).use(WeatherPlugin{});
        Fixture other;
        other.wire_handlers();
        PendingE2ECommand &cmd = other.run("set_wind", {"3"});
        check(cmd.is_consumed() && !cmd.succeeded(),
              "no plugin, no command, in another collection");
        check(cmd.error_message.find("not installed into the default "
                                     "collection") != std::string::npos,
              "and the unknown-command error names that cause");
    }

    // A host that wires its own handlers: no builtins, just the dispatcher.
    {
        Fixture f;
        register_plugin_commands(f.handlers);
        register_unknown_handler(f.handlers);
        register_cleanup(f.handlers);
        PluginContext(f.game, f.collection).use(WeatherPlugin{});
        check(f.run("set_wind", {"6"}).succeeded() && weather()->wind == 6.f,
              "register_plugin_commands on its own");
    }

    std::printf("plugin_e2e_commands: %d/%d checks passed\n",
                checks - failures, checks);
    return failures == 0 ? 0 : 1;
}
