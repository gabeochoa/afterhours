// Compile-out proof: without AFTER_HOURS_ENABLE_E2E_TESTING a plugin header
// carries no command code and PluginContext has no way to add one, while the
// plugin itself installs and ticks as usual. (The command handlers are proven
// absent by the symbol check in the PR: no set_time, expect_time,
// PluginE2ECommands, or PendingE2ECommand symbols in this binary.)
// Modeled on e2e_audio_volume_disabled_test.cpp.
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_SOKOL) && \
    !defined(AFTER_HOURS_USE_NONE)
#define AFTER_HOURS_USE_NONE 1
#endif

#include <cstdio>

#include <afterhours/src/plugins/time_of_day.h>

using namespace afterhours;

// Absence probes go through concepts: in a dependent context an invalid
// expression makes the concept false instead of a hard error.
template <typename T>
concept HasAddE2ECommand = requires(T &ctx) {
    ctx.add_e2e_command("set_time", [](auto &) {});
};

static_assert(!HasAddE2ECommand<PluginContext>);
static_assert(InstallablePlugin<TimeOfDayPlugin>);

int main() {
    EntityCollection collection;
    EntityHelper::set_default_collection(&collection);
    SystemManager systems;
    PluginContext(systems, collection)
        .use(TimeOfDayPlugin{.hour = 9.f, .day_length_seconds = 240.f});
    systems.tick(EntityHelper::get_entities_for_mod(), 10.f);
    TimeOfDay *clock = EntityHelper::get_singleton_cmp<TimeOfDay>();
    const bool advanced = clock && clock->hour == 10.f;
    EntityHelper::set_default_collection(nullptr);
    if (!advanced) std::printf("  FAIL: the clock did not advance\n");
    return advanced ? 0 : 1;
}
