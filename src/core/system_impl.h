#pragma once

// Demangling and the system manager: registration by stage and group, the
// profile scope, the update and render lists, fixed ticks and run().
// Registration is startup work and the lists run once a frame, so the small
// forwards moved with the rest rather than staying as a second copy of the
// manager in every unit that registered a system.
//
// <cxxabi.h>, <typeinfo>, <cstdlib>, <algorithm> and <cmath> are here
// because only these bodies name them. Whether cxxabi exists is a property
// of the compiler and standard library, both of which are already
// fingerprint axes, so AFTER_HOURS_HAS_CXXABI needs no axis of its own.

#include "system.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <typeinfo>

#if __has_include(<cxxabi.h>)
#include <cxxabi.h>
#define AFTER_HOURS_HAS_CXXABI 1
#endif

namespace afterhours {

namespace detail {

AH_DEF std::string demangle_type(const char *mangled) {
#ifdef AFTER_HOURS_HAS_CXXABI
    int status = 0;
    char *out = abi::__cxa_demangle(mangled, nullptr, nullptr, &status);
    if (status == 0 && out) {
        std::string result(out);
        std::free(out);
        return result;
    }
#endif
    return std::string(mangled ? mangled : "?");
}

}  // namespace detail

AH_DEF std::string_view SystemBase::name() const {
    if (cached_name_.empty())
        cached_name_ = detail::demangle_type(typeid(*this).name());
    return cached_name_;
}

AH_DEF bool SystemBase::advance_lifecycle(const float dt) {
    const bool running = should_run(dt);
    if (running != active) {
        active = running;
        if (running)
            on_activate(dt);
        else
            on_deactivate(dt);
    }
    return running;
}

AH_DEF SystemProfileHook &SystemManager::profile_hook() {
    static SystemProfileHook hook;
    return hook;
}

AH_DEF void SystemManager::set_profile_hook(SystemProfileHook hook) {
    profile_hook() = std::move(hook);
}

AH_DEF SystemManager::ProfileScope::ProfileScope(const SystemBase *s,
                                                 SystemPhase p)
#if AFTERHOURS_ENABLE_PROFILING
    : timing(s->name(), p)
#endif
{
    // Unconditional, unlike the hook: a crash report wants the system
    // name whether or not anyone is profiling, and it is a pointer
    // store.
    crash::set_running_system(s->name().data());
    if (profile_hook()) {
        sys = s;
        phase = p;
        profile_hook().begin(s->name(), p);
    }
}

// Re-checked: a system may clear the hook while it runs, and calling
// a cleared std::function here would throw out of a destructor.
AH_DEF SystemManager::ProfileScope::~ProfileScope() {
#if AFTERHOURS_ENABLE_PROFILING
    timing.entity_count = entity_count;
#endif
    if (sys && profile_hook().end)
        profile_hook().end(sys->name(), phase, entity_count);
    crash::set_running_system(nullptr);
}

AH_DEF void SystemManager::assign_group(
    SystemBase *sys, std::string_view group) {
    system_groups[sys] = std::string(group);
}

AH_DEF bool SystemManager::system_group_enabled(SystemBase *sys) const {
    const auto it = system_groups.find(sys);
    if (it == system_groups.end()) return true;
    const auto g = group_states.find(it->second);
    return g == group_states.end() || g->second;
}

AH_DEF void SystemManager::run_update_list(
    std::vector<std::unique_ptr<SystemBase>> &list, Entities &entities,
    const float dt, SystemPhase phase, bool merge_after) {
    for (auto &system : list) {
        if (!system_group_enabled(system.get()) ||
            !system->advance_lifecycle(dt))
            continue;
        ProfileScope profile_scope(system.get(), phase);
        system->once(dt);
        profile_scope.entity_count = run_system_over(
            *system, entities, dt, EntityHelper::get_default_collection(),
            false);
        system->after(dt);
        if (merge_after) EntityHelper::merge_entity_arrays();
    }
}

AH_DEF void SystemManager::run_render_list(
    std::vector<std::unique_ptr<SystemBase>> &list, Entities &entities,
    const float dt) {
    for (auto &system : list) {
        if (!system_group_enabled(system.get()) ||
            !system->advance_lifecycle(dt))
            continue;
        ProfileScope profile_scope(system.get(), SystemPhase::Render);
        system->once(dt);
        profile_scope.entity_count = run_system_over(
            *system, entities, dt, EntityHelper::get_default_collection(),
            false);
        system->after(dt);
#ifndef AFTERHOURS_SINGLE_RENDER_PASS
        const SystemBase &sys = *system;
        sys.once(dt);
        run_system_over(sys, entities, dt,
                        EntityHelper::get_default_collection(), false);
        sys.after(dt);
#endif
    }
}

AH_DEF void SystemManager::register_update_system(
    std::unique_ptr<SystemBase> system) {
    update_systems_.emplace_back(std::move(system));
}

AH_DEF void SystemManager::register_update_system(
    std::unique_ptr<SystemBase> system, std::string_view group) {
    assign_group(system.get(), group);
    update_systems_.emplace_back(std::move(system));
}

AH_DEF void SystemManager::register_fixed_update_system(
    std::unique_ptr<SystemBase> system) {
    fixed_update_systems_.emplace_back(std::move(system));
}

AH_DEF void SystemManager::register_fixed_update_system(
    std::unique_ptr<SystemBase> system, std::string_view group) {
    assign_group(system.get(), group);
    fixed_update_systems_.emplace_back(std::move(system));
}

AH_DEF void SystemManager::register_render_system(
    std::unique_ptr<SystemBase> system) {
    render_systems_.emplace_back(std::move(system));
}

AH_DEF void SystemManager::register_render_system(
    std::unique_ptr<SystemBase> system, std::string_view group) {
    assign_group(system.get(), group);
    render_systems_.emplace_back(std::move(system));
}

AH_DEF void SystemManager::register_system(
    Stage stage, std::unique_ptr<SystemBase> system, std::string_view group) {
    if (!group.empty()) assign_group(system.get(), group);
    switch (stage) {
        case Stage::PreUpdate:
            pre_update_systems.emplace_back(std::move(system));
            break;
        case Stage::FixedUpdate:
            fixed_update_systems_.emplace_back(std::move(system));
            break;
        case Stage::Update:
            update_systems_.emplace_back(std::move(system));
            break;
        case Stage::PostUpdate:
            post_update_systems.emplace_back(std::move(system));
            break;
        case Stage::PreRender:
            pre_render_systems.emplace_back(std::move(system));
            break;
        case Stage::Render:
            render_systems_.emplace_back(std::move(system));
            break;
        case Stage::OverlayRender:
            overlay_render_systems.emplace_back(std::move(system));
            break;
    }
}

AH_DEF void SystemManager::register_system(Stage stage,
                     const std::function<void(float)> &cb,
                     std::string_view group) {
    register_system(stage, std::make_unique<CallbackSystem>(cb), group);
}

AH_DEF void SystemManager::set_group_enabled(
    std::string_view group, bool enabled) {
    group_states[std::string(group)] = enabled;
}

AH_DEF bool SystemManager::group_enabled(std::string_view group) const {
    const auto it = group_states.find(std::string(group));
    return it == group_states.end() || it->second;
}

AH_DEF std::vector<std::string_view> SystemManager::systems_in_group(
    std::string_view group) const {
    std::vector<std::string_view> out;
    auto scan = [&](const auto &list) {
        for (const auto &sys : list) {
            const auto it = system_groups.find(sys.get());
            if (it != system_groups.end() && it->second == group)
                out.push_back(sys->name());
        }
    };
    scan(pre_update_systems);
    scan(update_systems_);
    scan(post_update_systems);
    scan(fixed_update_systems_);
    scan(pre_render_systems);
    scan(render_systems_);
    scan(overlay_render_systems);
    return out;
}

AH_DEF void SystemManager::register_update_system(
    const std::function<void(float)> &cb) {
    register_update_system(std::make_unique<CallbackSystem>(cb));
}

AH_DEF void SystemManager::register_fixed_update_system(
    const std::function<void(float)> &cb) {
    register_fixed_update_system(std::make_unique<CallbackSystem>(cb));
}

AH_DEF void SystemManager::register_render_system(
    const std::function<void(float)> &cb) {
    register_render_system(std::make_unique<CallbackSystem>(cb));
}

AH_DEF void SystemManager::tick(Entities &entities, const float dt) {
    run_update_list(pre_update_systems, entities, dt, SystemPhase::Update,
                    true);
    run_update_list(update_systems_, entities, dt, SystemPhase::Update,
                    true);
    run_update_list(post_update_systems, entities, dt, SystemPhase::Update,
                    true);
}

AH_DEF void SystemManager::fixed_tick(Entities &entities, const float dt) {
    run_update_list(fixed_update_systems_, entities, dt,
                    SystemPhase::FixedUpdate, false);
}

AH_DEF void SystemManager::render(Entities &entities, const float dt) {
    run_render_list(pre_render_systems, entities, dt);
    run_render_list(render_systems_, entities, dt);
    run_render_list(overlay_render_systems, entities, dt);
}

AH_DEF void SystemManager::tick_all(Entities &entities, const float dt) { tick(entities, dt); }

AH_DEF void SystemManager::fixed_tick_all(Entities &entities, const float dt) {
    VALIDATE(fixed_tick_rate > 0.f, "fixed_tick_rate must be positive");
    accumulator += dt;
    int num_ticks = (int) std::floor(accumulator / fixed_tick_rate);
    accumulator -= (float) num_ticks * fixed_tick_rate;
    if (max_fixed_ticks > 0) num_ticks = std::min(num_ticks, max_fixed_ticks);

    while (num_ticks > 0) {
        fixed_tick(entities, fixed_tick_rate);
        num_ticks--;
    }
}

AH_DEF void SystemManager::render_all(const float dt) {
    auto &entities = EntityHelper::get_entities_for_mod();
    render(entities, dt);
}

AH_DEF void SystemManager::run(const float dt) {
    mouse_edges::begin_run();
    auto &entities = EntityHelper::get_entities_for_mod();
    fixed_tick_all(entities, dt);
    tick_all(entities, dt);

    EntityHelper::cleanup();

    render_all(dt);
}

}  // namespace afterhours
