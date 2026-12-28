
#pragma once

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstdint>

#include "../mouse_edges.h"
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <typeinfo>
#include <unordered_map>
#include <vector>

#include <cstdlib>
#if __has_include(<cxxabi.h>)
#include <cxxabi.h>
#define AFTER_HOURS_HAS_CXXABI 1
#endif

#include "../logging.h"
#include "base_component.h"
#include "entity.h"
#include "entity_helper.h"
#include "system_timing.h"

namespace afterhours {

// Negation wrapper for component queries
template<typename T>
struct Not {};

namespace tags {
template<auto... TagEnums>
struct All {};
template<auto... TagEnums>
struct Any {};
template<auto... TagEnums>
struct None {};
}  // namespace tags

template<typename... Ts>
struct type_list {};

template<typename List, typename T>
struct list_prepend;
template<typename... Ts, typename T>
struct list_prepend<type_list<Ts...>, T> {
    using type = type_list<T, Ts...>;
};

template<typename T, typename Enable = void>
struct is_component : std::false_type {};
template<typename T>
struct is_component<T, std::enable_if_t<std::is_base_of_v<BaseComponent, T>>>
    : std::true_type {};

// Support for Not<T> negation
template<typename T>
struct is_component<Not<T>,
                    std::enable_if_t<std::is_base_of_v<BaseComponent, T>>>
    : std::true_type {};

// Helper to detect Not<T> types
template<typename T>
struct is_not_component : std::false_type {};

template<typename T>
struct is_not_component<Not<T>> : std::true_type {};

template<typename T>
struct is_tag_type : std::false_type {};
template<auto... Es>
struct is_tag_type<tags::All<Es...>> : std::true_type {};
template<auto... Es>
struct is_tag_type<tags::Any<Es...>> : std::true_type {};
template<auto... Es>
struct is_tag_type<tags::None<Es...>> : std::true_type {};

// Helper to unwrap Not<T> to get T
template<typename T>
struct unwrap_not {
    using type = T;
};

template<typename T>
struct unwrap_not<Not<T>> {
    using type = T;
};

template<typename...>
struct filter_components;
template<>
struct filter_components<> {
    using type = type_list<>;
};
template<typename T, typename... Rest>
struct filter_components<T, Rest...> {
    using prev = typename filter_components<Rest...>::type;
    using type = std::conditional_t<is_component<T>::value &&
                                        !is_not_component<T>::value,
                                    typename list_prepend<prev, T>::type, prev>;
};
namespace detail {
// typeid hands back a mangled name. Called once per system, off the frame path.
inline std::string demangle_type(const char *mangled) {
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
} // namespace detail

class SystemBase {
   public:
    SystemBase() {}
    virtual ~SystemBase() {}

    // What a profile calls this system. Defaults to the derived type so
    // nothing has to be named by hand.
    virtual std::string_view name() const {
        if (cached_name_.empty())
            cached_name_ = detail::demangle_type(typeid(*this).name());
        return cached_name_;
    }

    // The manager calls the non-const overload. It forwards to the const one
    // so a system can override either and its gate is honoured.
    virtual bool should_run(const float dt) {
        return static_cast<const SystemBase &>(*this).should_run(dt);
    }
    virtual bool should_run(const float) const { return true; }
    virtual void on_activate(const float dt) {
        static_cast<const SystemBase &>(*this).on_activate(dt);
    }
    virtual void on_activate(const float) const {}
    virtual void on_deactivate(const float dt) {
        static_cast<const SystemBase &>(*this).on_deactivate(dt);
    }
    virtual void on_deactivate(const float) const {}
    bool is_active() const { return active; }
    bool advance_lifecycle(const float dt) {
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
    virtual void once(const float) {}
    virtual void once(const float) const {}
    virtual void on_iteration_begin(const float) {}
    virtual void on_iteration_begin(const float) const {}
    virtual void on_iteration_end(const float) {}
    virtual void on_iteration_end(const float) const {}
    virtual void after(const float) {}
    virtual void after(const float) const {}
    virtual bool should_iterate() const { return true; }

    // The only entity that can possibly match. Empty when the caller has to
    // scan. See System's override.
    virtual OptEntity only_possible_match(const EntityCollection &) const {
        return {};
    }

    virtual const std::vector<ComponentID> *membership_requirements() const {
        return nullptr;
    }

    // Hooks may run on fresh state, so they should be harmless there.
    virtual void on_session_dispose(const std::uint64_t) {}
    virtual void on_session_reset(const std::uint64_t) {}

    virtual void for_each(Entity &, const float) = 0;
    virtual void for_each(const Entity &, const float) const = 0;

    bool include_derived_children = false;
    bool ignore_temp_entities = false;

    virtual void for_each_derived(Entity &, const float) = 0;
    virtual void for_each_derived(const Entity &, const float) const = 0;

   private:
    mutable std::string cached_name_;
    bool active = false;
};

template<typename S>
concept IsSystem = std::is_base_of_v<SystemBase, S>;

template<typename List>
struct SystemForEachBase;
template<typename... Cs>
struct SystemForEachBase<type_list<Cs...>> {
    virtual void for_each_with(Entity &, Cs &..., const float) {}
    virtual void for_each_with(const Entity &, const Cs &...,
                               const float) const {}
    virtual void for_each_with_derived(Entity &, Cs &..., const float) {}
    virtual void for_each_with_derived(const Entity &, const Cs &...,
                                       const float) const {}
};

template<>
struct SystemForEachBase<type_list<>> {
    virtual void for_each_with(Entity &, const float) {}
    virtual void for_each_with(const Entity &, const float) const {}
    virtual void for_each_with_derived(Entity &, const float) {}
    virtual void for_each_with_derived(const Entity &, const float) const {}
};

template<typename... Components>
struct System
    : SystemBase,
      SystemForEachBase<typename filter_components<Components...>::type> {
    using ComponentsOnly = typename filter_components<Components...>::type;
    using ForEachBase = SystemForEachBase<ComponentsOnly>;

    template<typename>
    struct HasAllComponents;
    template<typename... Cs>
    struct HasAllComponents<type_list<Cs...>> {
        static bool value(const Entity &entity) {
            return (check_component<Cs>(entity) && ...);
        }
        static bool value_child(const Entity &entity) {
            return (check_component_child<Cs>(entity) && ...);
        }

       private:
        template<typename C>
        static bool check_component(const Entity &entity) {
            if constexpr (is_not_component<C>::value) {
                // Handle Not<T> - check that entity does NOT have the component
                using ComponentType = typename unwrap_not<C>::type;
                return !entity.template has<ComponentType>();
            } else {
                // Handle regular component - check that entity HAS the
                // component
                return entity.template has<C>();
            }
        }

        template<typename C>
        static bool check_component_child(const Entity &entity) {
            if constexpr (is_not_component<C>::value) {
                // Handle Not<T> - check that entity does NOT have the component
                using ComponentType = typename unwrap_not<C>::type;
                return !entity.template has_child_of<ComponentType>();
            } else {
                // Handle regular component - check that entity HAS the
                // component
                return entity.template has_child_of<C>();
            }
        }
    };
#ifdef _WIN32
    template<typename List>
    struct HasAllComponents {
        static bool value(const Entity &entity) {
            if constexpr (std::is_same_v<List, type_list<>>) {
                return true;
            } else {
                return HasAllComponents<List>::value(entity);
            }
        }
        static bool value_child(const Entity &entity) {
            if constexpr (std::is_same_v<List, type_list<>>) {
                return true;
            } else {
                return HasAllComponents<List>::value_child(entity);
            }
        }
    };
#else
    template<>
    struct HasAllComponents<type_list<>> {
        static bool value(const Entity &) { return true; }
        static bool value_child(const Entity &) { return true; }
    };
#endif

    template<typename>
    struct CallWithComponents;
    template<typename... Cs>
    struct CallWithComponents<type_list<Cs...>> {
        template<typename Self>
        static void call(Self *self, Entity &entity, const float dt) {
            static_cast<ForEachBase *>(self)->for_each_with(
                entity, entity.template get<Cs>()..., dt);
        }
        template<typename Self>
        static void call_const(const Self *self, const Entity &entity,
                               const float dt) {
            static_cast<const ForEachBase *>(self)->for_each_with(
                entity, entity.template get<Cs>()..., dt);
        }
    };
#ifdef _WIN32
    template<typename List>
    struct CallWithComponents {
        template<typename Self>
        static void call(Self *self, Entity &entity, const float dt) {
            if constexpr (std::is_same_v<List, type_list<>>) {
                self->for_each_with(entity, dt);
            } else {
                CallWithComponents<List>::call(self, entity, dt);
            }
        }
        template<typename Self>
        static void call_const(const Self *self, const Entity &entity,
                               const float dt) {
            if constexpr (std::is_same_v<List, type_list<>>) {
                self->for_each_with(entity, dt);
            } else {
                CallWithComponents<List>::call_const(self, entity, dt);
            }
        }
    };
#else
    template<>
    struct CallWithComponents<type_list<>> {
        template<typename Self>
        static void call(Self *self, Entity &entity, const float dt) {
            self->for_each_with(entity, dt);
        }
        template<typename Self>
        static void call_const(const Self *self, const Entity &entity,
                               const float dt) {
            self->for_each_with(entity, dt);
        }
    };
#endif

    template<typename>
    struct CallWithChildComponents;
    template<typename... Cs>
    struct CallWithChildComponents<type_list<Cs...>> {
        template<typename Self>
        static void call(Self *self, Entity &entity, const float dt) {
            static_cast<ForEachBase *>(self)->for_each_with_derived(
                entity, entity.template get_with_child<Cs>()..., dt);
        }
        template<typename Self>
        static void call_const(const Self *self, const Entity &entity,
                               const float dt) {
            static_cast<const ForEachBase *>(self)->for_each_with_derived(
                entity, entity.template get_with_child<Cs>()..., dt);
        }
    };
#ifdef _WIN32
    template<typename List>
    struct CallWithChildComponents {
        template<typename Self>
        static void call(Self *self, Entity &entity, const float dt) {
            if constexpr (std::is_same_v<List, type_list<>>) {
                self->for_each_with(entity, dt);
            } else {
                CallWithChildComponents<List>::call(self, entity, dt);
            }
        }
        template<typename Self>
        static void call_const(const Self *self, const Entity &entity,
                               const float dt) {
            if constexpr (std::is_same_v<List, type_list<>>) {
                self->for_each_with(entity, dt);
            } else {
                CallWithChildComponents<List>::call_const(self, entity, dt);
            }
        }
    };
#else
    template<>
    struct CallWithChildComponents<type_list<>> {
        template<typename Self>
        static void call(Self *self, Entity &entity, const float dt) {
            self->for_each_with(entity, dt);
        }
        template<typename Self>
        static void call_const(const Self *self, const Entity &entity,
                               const float dt) {
            self->for_each_with(entity, dt);
        }
    };
#endif

    template<typename...>
    struct AllMask {
        static TagBitset value() { return {}; }
    };
    template<auto... Es>
    struct AllMask<tags::All<Es...>> {
        static TagBitset value() {
            TagBitset m;
            (m.set(static_cast<TagId>(Es)), ...);
            return m;
        }
    };
    template<typename...>
    struct AnyMask {
        static TagBitset value() { return {}; }
    };
    template<auto... Es>
    struct AnyMask<tags::Any<Es...>> {
        static TagBitset value() {
            TagBitset m;
            (m.set(static_cast<TagId>(Es)), ...);
            return m;
        }
    };
    template<typename...>
    struct NoneMask {
        static TagBitset value() { return {}; }
    };
    template<auto... Es>
    struct NoneMask<tags::None<Es...>> {
        static TagBitset value() {
            TagBitset m;
            (m.set(static_cast<TagId>(Es)), ...);
            return m;
        }
    };

    static constexpr bool has_tag_requirements =
        (is_tag_type<Components>::value || ...);

    static TagBitset required_all_mask() {
        static TagBitset m = (TagBitset{} | ... | AllMask<Components>::value());
        return m;
    }

    static TagBitset required_any_mask() {
        static TagBitset m = (TagBitset{} | ... | AnyMask<Components>::value());
        return m;
    }

    static TagBitset forbidden_mask() {
        static TagBitset m =
            (TagBitset{} | ... | NoneMask<Components>::value());
        return m;
    }

    static bool tags_ok(const Entity &entity) {
        if constexpr (!has_tag_requirements) {
            (void) entity;
            return true;
        } else {
            const TagBitset &all = required_all_mask();
            const TagBitset &any = required_any_mask();
            const TagBitset &none = forbidden_mask();
            if (all.any() && !entity.hasAllTags(all)) return false;
            if (any.any() && !entity.hasAnyTag(any)) return false;
            if (none.any() && !entity.hasNoTags(none)) return false;
            return true;
        }
    }

    void for_each(Entity &entity, const float dt) override {
        if (!tags_ok(entity)) return;
        bool has_all = HasAllComponents<ComponentsOnly>::value(entity);
        if (has_all) {
            CallWithComponents<ComponentsOnly>::call(this, entity, dt);
        }
    }

    void for_each_derived(Entity &entity, const float dt) override {
        if (!tags_ok(entity)) return;
        if (HasAllComponents<ComponentsOnly>::value_child(entity)) {
            CallWithChildComponents<ComponentsOnly>::call(this, entity, dt);
        }
    }

    void for_each_derived(const Entity &entity, const float dt) const override {
        if (!tags_ok(entity)) return;
        if (HasAllComponents<ComponentsOnly>::value_child(entity)) {
            CallWithChildComponents<ComponentsOnly>::call_const(this, entity,
                                                                dt);
        }
    }

    void for_each(const Entity &entity, const float dt) const override {
        if (!tags_ok(entity)) return;
        if (HasAllComponents<ComponentsOnly>::value(entity)) {
            CallWithComponents<ComponentsOnly>::call_const(this, entity, dt);
        }
    }

    // Every component this system wants is a registered singleton, so at most
    // one entity holds them all and the rest cannot match. Hand that entity
    // back and the caller skips the scan. Null means scan as before.
    template<typename>
    struct OnlySingletons;
    template<typename... Cs>
    struct OnlySingletons<type_list<Cs...>> {
        static OptEntity find(const EntityCollection &coll) {
            OptEntity match;
            const bool ok = (one<Cs>(coll, match) && ...);
            return ok ? match : OptEntity{};
        }

       private:
        template<typename C>
        static bool one(const EntityCollection &coll, OptEntity &match) {
            // Not<T> rules entities out rather than in, so it says nothing
            // about where to look. for_each still checks it.
            if constexpr (is_not_component<C>::value) return true;
            else {
                OptEntity ent = coll.singleton_entity_if_registered(
                    components::get_type_id<C>());
                if (!ent.has_value()) return false;
                // Two singletons on different entities: nothing has both.
                if (match.has_value() && match.value() != ent.value())
                    return false;
                match = ent;
                return true;
            }
        }
    };

    OptEntity only_possible_match(const EntityCollection &coll) const override {
        // A derived component is not the one in the singleton map, so the
        // entity holding it is not the one we would find.
        if (include_derived_children) return {};
        return OnlySingletons<ComponentsOnly>::find(coll);
    }

    template<typename>
    struct PositiveIds;
    template<typename... Cs>
    struct PositiveIds<type_list<Cs...>> {
        static const std::vector<ComponentID> &get() {
            static const std::vector<ComponentID> ids{
                components::get_type_id<Cs>()...};
            return ids;
        }
    };

    const std::vector<ComponentID> *membership_requirements() const override {
        const auto &ids = PositiveIds<ComponentsOnly>::get();
        return ids.empty() ? nullptr : &ids;
    }

    using ForEachBase::for_each_with;
    using ForEachBase::for_each_with_derived;
};

struct CallbackSystem : System<> {
    std::function<void(float)> cb_;
    CallbackSystem(const std::function<void(float)> &cb) : cb_(cb) {}
    bool should_iterate() const override { return false; }
    void once(const float dt) override { cb_(dt); }
};

enum class Stage {
    PreUpdate,
    FixedUpdate,
    Update,
    PostUpdate,
    PreRender,
    Render,
    OverlayRender
};

// Separates a render cost from an update cost with the same name.
enum struct SystemPhase { Update, FixedUpdate, Render };

// Brackets every system the manager runs, including the library's own. Without
// it a consumer can only time systems it wrote.
struct SystemProfileHook {
    std::function<void(std::string_view, SystemPhase)> begin;
    std::function<void(std::string_view, SystemPhase, int)> end;
    explicit operator bool() const { return begin && end; }
};

// One iteration pass, shared by every phase and by the UI collection runner.
// Templated on the system so the const render pass still picks the const
// for_each overloads. Returns entities visited (entries iterated, not matches).
template<typename Sys>
inline int run_system_over(Sys &system, Entities &entities, const float dt,
                            const EntityCollection &coll,
                            const bool skip_cleanup) {
    if (!system.should_iterate()) return 0;
    system.on_iteration_begin(dt);
    int visited = 0;

    auto visit = [&](auto &entity) {
        ++visited;
        if (system.include_derived_children)
            system.for_each_derived(entity, dt);
        else
            system.for_each(entity, dt);
    };

    if (OptEntity only = system.only_possible_match(coll);
        only.has_value()) {
        Entity &ent = *only.value();
        if (!skip_cleanup || !ent.cleanup) visit(ent);
    } else if (!system.include_derived_children &&
               system.membership_requirements() &&
               &entities == &coll.get_entities()) {
        const Entities candidates =
            coll.membership_candidates(*system.membership_requirements());
        for (const auto &entity : candidates) {
            if (!entity) continue;
            if (skip_cleanup && entity->cleanup) continue;
            visit(*entity);
        }
    } else {
        // Index-based so a push_back to entities (e.g. a for_each that
        // triggers a merge) doesn't invalidate our iterator.
        const std::size_t entity_count = entities.size();
        for (std::size_t idx = 0; idx < entity_count; ++idx) {
            const auto &entity = entities[idx];
            if (!entity) continue;
            if (skip_cleanup && entity->cleanup) continue;
            visit(*entity);
        }
    }
    system.on_iteration_end(dt);
    return visited;
}

struct SystemManager {
    // Static: set once, not per manager. Apps often have several.
    static SystemProfileHook &profile_hook() {
        static SystemProfileHook hook;
        return hook;
    }
    static void set_profile_hook(SystemProfileHook hook) {
        profile_hook() = std::move(hook);
    }

    // Frame identity for once-per-frame sampling (input mouse edges).
    // The clock lives in mouse_edges.h because the graphics API reads
    // it too. run() opens a frame before any system ticks; once an app
    // calls graphics::end_frame() or end_drawing(), that boundary owns
    // the frame instead, so several managers in one frame agree.
    static std::uint64_t frame_count() { return mouse_edges::frame(); }

   private:

    struct ProfileScope {
        const SystemBase *sys = nullptr;
        SystemPhase phase{};
        int entity_count = 0;
#if AFTERHOURS_ENABLE_PROFILING
        profiling::detail::TimingScope timing;
#endif
        ProfileScope(const SystemBase *s, SystemPhase p)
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
        ~ProfileScope() {
#if AFTERHOURS_ENABLE_PROFILING
            timing.entity_count = entity_count;
#endif
            if (sys && profile_hook().end)
                profile_hook().end(sys->name(), phase, entity_count);
            crash::set_running_system(nullptr);
        }
        ProfileScope(const ProfileScope &) = delete;
        ProfileScope &operator=(const ProfileScope &) = delete;
    };

    struct SessionCallScope {
        SystemManager &manager;
        explicit SessionCallScope(SystemManager &m) : manager(m) {
            if (manager.session_call_depth++ == 0) manager.sync_session();
        }
        ~SessionCallScope() { --manager.session_call_depth; }
        SessionCallScope(const SessionCallScope &) = delete;
        SessionCallScope &operator=(const SessionCallScope &) = delete;
    };

   public:
    constexpr static float FIXED_TICK_RATE = 1.f / 120.f;
    float fixed_tick_rate = FIXED_TICK_RATE;
    int max_fixed_ticks = 0;
    float accumulator = 0.f;

    std::vector<std::unique_ptr<SystemBase>> update_systems_;
    std::vector<std::unique_ptr<SystemBase>> fixed_update_systems_;
    std::vector<std::unique_ptr<SystemBase>> render_systems_;
    std::vector<std::unique_ptr<SystemBase>> pre_update_systems;
    std::vector<std::unique_ptr<SystemBase>> post_update_systems;
    std::vector<std::unique_ptr<SystemBase>> pre_render_systems;
    std::vector<std::unique_ptr<SystemBase>> overlay_render_systems;

   private:
    std::unordered_map<SystemBase *, std::string> system_groups;
    std::unordered_map<std::string, bool> group_states;

    std::vector<SystemBase *> registration_order;
    std::vector<SystemBase *> disposed_systems;
    const EntityCollection *session_collection = nullptr;
    std::uint64_t seen_session_generation = 0;
    bool session_seen = false;
    int session_call_depth = 0;

    std::string_view group_of(SystemBase *sys) const {
        const auto it = system_groups.find(sys);
        return it == system_groups.end() ? std::string_view{}
                                         : std::string_view(it->second);
    }

    void adopt_session(const EntityCollection &collection) {
        session_collection = &collection;
        seen_session_generation = collection.session_generation();
        session_seen = true;
    }

    // Public stage vectors may be cleared or pushed to directly.
    void reconcile_registration_order() {
        std::vector<SystemBase *> live;
        for (const auto *list : {&pre_update_systems, &update_systems_,
                                 &post_update_systems,
                                 &fixed_update_systems_, &pre_render_systems,
                                 &render_systems_, &overlay_render_systems})
            for (const auto &sys : *list)
                if (sys) live.push_back(sys.get());
        const auto is_live = [&](SystemBase *sys) {
            return std::find(live.begin(), live.end(), sys) != live.end();
        };
        std::erase_if(registration_order,
                      [&](SystemBase *sys) { return !is_live(sys); });
        std::erase_if(disposed_systems,
                      [&](SystemBase *sys) { return !is_live(sys); });
        for (SystemBase *sys : live)
            if (std::find(registration_order.begin(),
                          registration_order.end(),
                          sys) == registration_order.end())
                registration_order.push_back(sys);
    }
    bool has_systems() {
        if (registration_order.empty()) reconcile_registration_order();
        return !registration_order.empty();
    }
    bool session_ready() {
        if (!has_systems()) return false;
        if (!session_seen)
            adopt_session(EntityHelper::get_default_collection());
        return true;
    }

    // Snapshot first: a callback may register another system.
    template<typename Fn>
    void each_matching(bool all, std::string_view group, bool reverse, Fn fn) {
        reconcile_registration_order();
        std::vector<SystemBase *> order = registration_order;
        if (reverse) std::reverse(order.begin(), order.end());
        for (SystemBase *sys : order)
            if (all || group_of(sys) == group) fn(sys);
    }
    void dispose_matching(bool all, std::string_view group,
                          std::uint64_t generation) {
        each_matching(all, group, true, [&](SystemBase *sys) {
            if (std::find(disposed_systems.begin(), disposed_systems.end(),
                          sys) != disposed_systems.end())
                return;
            // Mark first, so a reentrant dispose can't repeat it.
            disposed_systems.push_back(sys);
            sys->on_session_dispose(generation);
        });
    }
    void reset_matching(bool all, std::string_view group,
                        std::uint64_t generation) {
        each_matching(all, group, false, [&](SystemBase *sys) {
            std::erase(disposed_systems, sys);
            sys->on_session_reset(generation);
        });
    }

    void assign_group(SystemBase *sys, std::string_view group) {
        system_groups[sys] = std::string(group);
    }

    bool system_group_enabled(SystemBase *sys) const {
        const auto it = system_groups.find(sys);
        if (it == system_groups.end()) return true;
        const auto g = group_states.find(it->second);
        return g == group_states.end() || g->second;
    }

    void run_update_list(std::vector<std::unique_ptr<SystemBase>> &list,
                         Entities &entities, const float dt,
                         SystemPhase phase, bool merge_after) {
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

    void run_render_list(std::vector<std::unique_ptr<SystemBase>> &list,
                         Entities &entities, const float dt) {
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

   public:
    void register_update_system(std::unique_ptr<SystemBase> system) {
        registration_order.push_back(system.get());
        update_systems_.emplace_back(std::move(system));
    }

    void register_update_system(std::unique_ptr<SystemBase> system,
                                std::string_view group) {
        assign_group(system.get(), group);
        registration_order.push_back(system.get());
        update_systems_.emplace_back(std::move(system));
    }

    void register_fixed_update_system(std::unique_ptr<SystemBase> system) {
        registration_order.push_back(system.get());
        fixed_update_systems_.emplace_back(std::move(system));
    }

    void register_fixed_update_system(std::unique_ptr<SystemBase> system,
                                      std::string_view group) {
        assign_group(system.get(), group);
        registration_order.push_back(system.get());
        fixed_update_systems_.emplace_back(std::move(system));
    }

    void register_render_system(std::unique_ptr<SystemBase> system) {
        registration_order.push_back(system.get());
        render_systems_.emplace_back(std::move(system));
    }

    void register_render_system(std::unique_ptr<SystemBase> system,
                                std::string_view group) {
        assign_group(system.get(), group);
        registration_order.push_back(system.get());
        render_systems_.emplace_back(std::move(system));
    }

    void register_system(Stage stage, std::unique_ptr<SystemBase> system,
                         std::string_view group = {}) {
        if (!group.empty()) assign_group(system.get(), group);
        registration_order.push_back(system.get());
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

    void register_system(Stage stage,
                         const std::function<void(float)> &cb,
                         std::string_view group = {}) {
        register_system(stage, std::make_unique<CallbackSystem>(cb), group);
    }

    void set_group_enabled(std::string_view group, bool enabled) {
        group_states[std::string(group)] = enabled;
    }

    bool group_enabled(std::string_view group) const {
        const auto it = group_states.find(std::string(group));
        return it == group_states.end() || it->second;
    }

    std::vector<std::string_view> systems_in_group(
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

    // Automatic dispose has no old world; dispose_session() first keeps it.
    bool sync_session(const EntityCollection &collection) {
        if (!has_systems()) return false;
        if (!session_seen) {
            adopt_session(collection);
            return false;
        }
        const std::uint64_t generation = collection.session_generation();
        if (session_collection == &collection &&
            seen_session_generation == generation)
            return false;
        const std::uint64_t ending = seen_session_generation;
        // Record first, so a syncing callback does nothing.
        session_collection = &collection;
        seen_session_generation = generation;
        dispose_matching(true, {}, ending);
        reset_matching(true, {}, generation);
        return true;
    }
    bool sync_session() {
        return sync_session(EntityHelper::get_default_collection());
    }

    std::uint64_t session_generation() const {
        return session_seen
                   ? seen_session_generation
                   : EntityHelper::get_default_collection()
                         .session_generation();
    }

    void dispose_session() {
        if (!session_ready()) return;
        dispose_matching(true, {}, seen_session_generation);
    }

    // Empty name means ungrouped; this doesn't mark the session synced.
    void dispose_session_group(std::string_view group) {
        if (!session_ready()) return;
        dispose_matching(false, group, seen_session_generation);
    }
    void reset_session_group(std::string_view group) {
        if (!session_ready()) return;
        reset_matching(false, group,
                       session_collection->session_generation());
    }

    void register_update_system(const std::function<void(float)> &cb) {
        register_update_system(std::make_unique<CallbackSystem>(cb));
    }

    void register_fixed_update_system(const std::function<void(float)> &cb) {
        register_fixed_update_system(std::make_unique<CallbackSystem>(cb));
    }

    void register_render_system(const std::function<void(float)> &cb) {
        register_render_system(std::make_unique<CallbackSystem>(cb));
    }

    void tick(Entities &entities, const float dt) {
        SessionCallScope session(*this);
        run_update_list(pre_update_systems, entities, dt, SystemPhase::Update,
                        true);
        run_update_list(update_systems_, entities, dt, SystemPhase::Update,
                        true);
        run_update_list(post_update_systems, entities, dt, SystemPhase::Update,
                        true);
    }

    void fixed_tick(Entities &entities, const float dt) {
        SessionCallScope session(*this);
        run_update_list(fixed_update_systems_, entities, dt,
                        SystemPhase::FixedUpdate, false);
    }

    void render(Entities &entities, const float dt) {
        SessionCallScope session(*this);
        run_render_list(pre_render_systems, entities, dt);
        run_render_list(render_systems_, entities, dt);
        run_render_list(overlay_render_systems, entities, dt);
    }

    void tick_all(Entities &entities, const float dt) { tick(entities, dt); }

    void fixed_tick_all(Entities &entities, const float dt) {
        SessionCallScope session(*this);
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

    void render_all(const float dt) {
        SessionCallScope session(*this);
        auto &entities = EntityHelper::get_entities_for_mod();
        render(entities, dt);
    }

    void run(const float dt) {
        SessionCallScope session(*this);
        mouse_edges::begin_run();
        auto &entities = EntityHelper::get_entities_for_mod();
        fixed_tick_all(entities, dt);
        tick_all(entities, dt);

        EntityHelper::cleanup();

        render_all(dt);
    }
};
}  // namespace afterhours
