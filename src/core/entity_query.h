#pragma once

#include <algorithm>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#if defined(AFTER_HOURS_DEBUG)
#include <source_location>
#endif
#include <type_traits>
#include <utility>
#include <vector>

#include "../config.h"
#include "../logging.h"
#include "entity.h"
#include "entity_helper.h"

// Opt-in via config.h (AFTER_HOURS_ENABLE_RANDOM): seedable gen_random()
// through RandomEngine. Off keeps <random> out of the build and uses a
// small thread-local generator instead, which is still unbiased and can't
// race another thread's picks the way rand() could.
#if AFTER_HOURS_RANDOM_ENABLED
#include "../random_engine.h"
#else
#include "query_random.h"
#endif
namespace afterhours {

template<typename Derived = void>  //
struct EntityQuery {
    using TReturn =
        std::conditional_t<std::is_same_v<Derived, void>, EntityQuery, Derived>;

    using FilterFn = std::function<bool(const Entity &)>;
    using OrderByFn = std::function<bool(const Entity &, const Entity &)>;

    // -----------------------------------------------------------------------
    // Modification base class.
    //
    // This is the original virtual-dispatch filter system. It is kept for
    // backward compatibility so that custom EntityQuery subclasses (e.g.
    // examples/catalog/core/custom_queries) can still define their own
    // Modification subclasses and register them via add_mod().
    //
    // >>> MIGRATION NOTICE <<<
    // The built-in Modification subclasses (Not, Limit, WhereID, etc.) are
    // deprecated. Prefer using add_filter() with a lambda or std::function
    // instead, which avoids the virtual-dispatch overhead.
    //
    // To opt in to the optimized path now, #define
    // SKIP_ENTITY_QUERY_MODIFICATIONS before including this header. This
    // removes the built-in struct definitions and makes the where*() methods
    // use direct lambdas.
    //
    // Custom Modification subclasses registered via add_mod() continue to
    // work regardless of the define.
    // -----------------------------------------------------------------------
    struct Modification {
        virtual ~Modification() = default;
        virtual bool operator()(const Entity &) const = 0;
    };

    // add_mod: accepts a heap-allocated Modification* and takes ownership of
    // it. Custom EntityQuery subclasses should continue to use this.
    TReturn &add_mod(Modification *mod) {
        mods.push_back(
            Mod{.modification = std::shared_ptr<Modification>(mod)});
        return static_cast<TReturn &>(*this);
    }

    // add_filter: preferred way to register filters in new code.
    TReturn &add_filter(FilterFn fn) {
        mods.push_back(Mod{.fn = std::move(fn)});
        return static_cast<TReturn &>(*this);
    }

    // Seeds the candidate set from the O(1) id lookup instead of scanning every id.
    void seed_from_id(const int id) {
        if (!source || !source_temp_empty || seed.has_value()) return;
        seed.emplace();
        const OptEntity found = source->getEntityForID(id);
        if (found)
            seed->push_back(source->getEntityAsSharedPtr(found.asE()));
    }

    // -----------------------------------------------------------------------
    // Built-in Modification subclasses (backward-compatible, virtual path).
    // Define SKIP_ENTITY_QUERY_MODIFICATIONS to remove these and use the
    // direct-lambda fast path instead.
    // -----------------------------------------------------------------------
#ifndef SKIP_ENTITY_QUERY_MODIFICATIONS

    struct Not : Modification {
        std::unique_ptr<Modification> mod;
        explicit Not(Modification *m) : mod(m) {}
        bool operator()(const Entity &entity) const override {
            return !((*mod)(entity));
        }
    };

    struct Limit : Modification {
        int amount;
        mutable int amount_taken;
        explicit Limit(const int amt) : amount(amt), amount_taken(0) {}
        bool operator()(const Entity &) const override {
            // Use >= so take(n) yields exactly n entities (and first()==take(1)
            // yields 1). With > this let through n+1 (first() returned 2).
            if (amount_taken >= amount) return false;
            amount_taken++;
            return true;
        }
    };
    TReturn &take(const int amount) { return add_limit(amount); }
    TReturn &first() { return take(1); }

    // The entities registered under `key` in an index built by
    // EntityCollection::add_index. The filter is always added and is on its
    // own the correct answer, so seeding is purely a narrowing of what gets
    // walked: an unseedable query still returns the same set, just slower.
    template<typename C, typename Key>
    TReturn &whereIndexed(const Key &key) {
        if (!source) {
            log_error("whereIndexed needs a query built from a collection");
            return add_filter([](const Entity &) { return false; });
        }
        if (source_temp_empty && !seed.has_value()) {
            seed.emplace();
            for (const EntityHandle h : source->indexed<C, Key>(key)) {
                ++EntityCollection::stats().bucket_resolves;
                // A row whose entity died since the last rebuild resolves to
                // nothing and is dropped, which is why buckets hold handles.
                if (const OptEntity e = source->resolve(h))
                    seed->push_back(source->getEntityAsSharedPtr(e.asE()));
            }
        }
        return add_filter(source->index_predicate<C, Key>(key));
    }

    struct WhereID : Modification {
        int id;
        explicit WhereID(const int idIn) : id(idIn) {}
        bool operator()(const Entity &entity) const override {
            return entity.id == id;
        }
    };
    TReturn &whereID(const int id) {
        seed_from_id(id);
        return add_mod(new WhereID(id));
    }
    TReturn &whereNotID(const int id) {
        return add_mod(new Not(new WhereID(id)));
    }

    struct WhereMarkedForCleanup : Modification {
        bool operator()(const Entity &entity) const override {
            return entity.cleanup;
        }
    };
    TReturn &whereMarkedForCleanup() {
        return add_mod(new WhereMarkedForCleanup());
    }
    TReturn &whereNotMarkedForCleanup() {
        return add_mod(new Not(new WhereMarkedForCleanup()));
    }

    template<typename... Ts>
    struct WhereHasComponent : Modification {
        bool operator()(const Entity &entity) const override {
            return entity.has<Ts...>();
        }
    };
    template<typename... Ts>
    auto &whereHasComponent() {
        static_assert(sizeof...(Ts) > 0,
                      "whereHasComponent<> needs at least one component type");
        (note_required(components::get_type_id<Ts>()), ...);
        return add_mod(new WhereHasComponent<Ts...>());
    }
    template<typename T>
    auto &whereMissingComponent() {
        return add_mod(new Not(new WhereHasComponent<T>()));
    }

    struct WhereLambda : Modification {
        std::function<bool(const Entity &)> filter;
        explicit WhereLambda(const std::function<bool(const Entity &)> &cb)
            : filter(cb) {}
        bool operator()(const Entity &entity) const override {
            return filter(entity);
        }
    };
    TReturn &whereLambda(const std::function<bool(const Entity &)> &fn) {
        return add_mod(new WhereLambda(fn));
    }
    TReturn &whereLambdaIf(const bool cond,
                           const std::function<bool(const Entity &)> &fn) {
        if (cond) return whereLambda(fn);
        return static_cast<TReturn &>(*this);
    }

    struct WhereHasTag : Modification {
        TagId id;
        explicit WhereHasTag(const TagId idIn) : id(idIn) {}
        bool operator()(const Entity &entity) const override {
            return entity.hasTag(id);
        }
    };
    TReturn &whereHasTag(const TagId id) {
        return add_mod(new WhereHasTag(id));
    }

    struct WhereHasAllTags : Modification {
        TagBitset mask;
        explicit WhereHasAllTags(const TagBitset &m) : mask(m) {}
        bool operator()(const Entity &entity) const override {
            return entity.hasAllTags(mask);
        }
    };
    TReturn &whereHasAllTags(const TagBitset &mask) {
        return add_mod(new WhereHasAllTags(mask));
    }

    struct WhereHasAnyTag : Modification {
        TagBitset mask;
        explicit WhereHasAnyTag(const TagBitset &m) : mask(m) {}
        bool operator()(const Entity &entity) const override {
            return entity.hasAnyTag(mask);
        }
    };
    TReturn &whereHasAnyTag(const TagBitset &mask) {
        return add_mod(new WhereHasAnyTag(mask));
    }

    struct WhereHasNoTags : Modification {
        TagBitset mask;
        explicit WhereHasNoTags(const TagBitset &m) : mask(m) {}
        bool operator()(const Entity &entity) const override {
            return entity.hasNoTags(mask);
        }
    };
    TReturn &whereHasNoTags(const TagBitset &mask) {
        return add_mod(new WhereHasNoTags(mask));
    }

    TReturn &whereLambdaExistsAndTrue(
        const std::function<bool(const Entity &)> &fn) {
        if (fn) return add_mod(new WhereLambda(fn));
        return static_cast<TReturn &>(*this);
    }

    struct OrderBy {
        virtual ~OrderBy() {}
        virtual bool operator()(const Entity &a, const Entity &b) = 0;
    };

    struct OrderByLambda : OrderBy {
        OrderByFn sortFn;
        explicit OrderByLambda(const OrderByFn &sortFnIn) : sortFn(sortFnIn) {}
        bool operator()(const Entity &a, const Entity &b) override {
            return sortFn(a, b);
        }
    };

    // Ties keep iteration order, so an ordered result is one particular
    // list rather than whichever one the sort happened to produce, and
    // orderByMin(k).gen_first() still agrees with gen_min_by(k).
    TReturn &orderByLambda(const OrderByFn &sortfn) {
        if (orderby) {
            log_error(
                "We only apply the first order by in a query at the moment");
            return static_cast<TReturn &>(*this);
        }
        orderby = sortfn;
        orderby_index = mods.size();
        return static_cast<TReturn &>(*this);
    }

#else  // SKIP_ENTITY_QUERY_MODIFICATIONS -- optimized direct-lambda path

    TReturn &take(const int amount) { return add_limit(amount); }
    TReturn &first() { return take(1); }

    TReturn &whereID(const int id) {
        seed_from_id(id);
        return add_filter([id](const Entity &e) { return e.id == id; });
    }
    TReturn &whereNotID(const int id) {
        return add_filter([id](const Entity &e) { return e.id != id; });
    }

    TReturn &whereMarkedForCleanup() {
        return add_filter([](const Entity &e) { return e.cleanup; });
    }
    TReturn &whereNotMarkedForCleanup() {
        return add_filter([](const Entity &e) { return !e.cleanup; });
    }

    template<typename... Ts>
    auto &whereHasComponent() {
        static_assert(sizeof...(Ts) > 0,
                      "whereHasComponent<> needs at least one component type");
        (note_required(components::get_type_id<Ts>()), ...);
        return add_filter([](const Entity &e) { return e.has<Ts...>(); });
    }
    template<typename T>
    auto &whereMissingComponent() {
        return add_filter([](const Entity &e) { return !e.has<T>(); });
    }

    TReturn &whereLambda(const std::function<bool(const Entity &)> &fn) {
        return add_filter(fn);
    }
    TReturn &whereLambdaIf(const bool cond,
                           const std::function<bool(const Entity &)> &fn) {
        if (cond) return whereLambda(fn);
        return static_cast<TReturn &>(*this);
    }

    TReturn &whereHasTag(const TagId id) {
        return add_filter([id](const Entity &e) { return e.hasTag(id); });
    }

    TReturn &whereHasAllTags(const TagBitset &mask) {
        return add_filter(
            [mask](const Entity &e) { return e.hasAllTags(mask); });
    }

    TReturn &whereHasAnyTag(const TagBitset &mask) {
        return add_filter(
            [mask](const Entity &e) { return e.hasAnyTag(mask); });
    }

    TReturn &whereHasNoTags(const TagBitset &mask) {
        return add_filter(
            [mask](const Entity &e) { return e.hasNoTags(mask); });
    }

    TReturn &whereLambdaExistsAndTrue(
        const std::function<bool(const Entity &)> &fn) {
        if (fn) return add_filter(fn);
        return static_cast<TReturn &>(*this);
    }

    // Ties keep iteration order, so an ordered result is one particular
    // list rather than whichever one the sort happened to produce, and
    // orderByMin(k).gen_first() still agrees with gen_min_by(k).
    TReturn &orderByLambda(const OrderByFn &sortfn) {
        if (orderby) {
            log_error(
                "We only apply the first order by in a query at the moment");
            return static_cast<TReturn &>(*this);
        }
        orderby = sortfn;
        orderby_index = mods.size();
        return static_cast<TReturn &>(*this);
    }

#endif  // SKIP_ENTITY_QUERY_MODIFICATIONS

    // -----------------------------------------------------------------------
    // Component-scoped filters (shared by both paths). Both imply has<T>() and
    // short-circuit on it, so the predicate never sees a missing component.
    // -----------------------------------------------------------------------
    template<typename T, typename Fn>
    TReturn &whereComponentAndLambda(Fn &&pred) {
        note_required(components::get_type_id<T>());
        return add_filter([pred = std::forward<Fn>(pred)](const Entity &e) {
            return e.has<T>() && pred(e.get<T>());
        });
    }

    // The value is copied into the filter; a FilterFn outlives the call.
    template<typename T, typename M>
    TReturn &whereFieldHasValue(M T::*field, std::type_identity_t<M> value) {
        note_required(components::get_type_id<T>());
        return add_filter([field, value = std::move(value)](const Entity &e) {
            return e.has<T>() && e.get<T>().*field == value;
        });
    }

    // Sort the whole set by projected key; pairs with gen_min_by/gen_max_by,
    // so orderByMin(k).gen_first() and gen_min_by(k) agree.
    template<typename KeyFn>
    TReturn &orderByMin(KeyFn key_fn) {
        return orderByLambda([key_fn](const Entity &a, const Entity &b) {
            return key_fn(a) < key_fn(b);
        });
    }

    template<typename KeyFn>
    TReturn &orderByMax(KeyFn key_fn) {
        return orderByLambda([key_fn](const Entity &a, const Entity &b) {
            return key_fn(b) < key_fn(a);
        });
    }

    // -----------------------------------------------------------------------
    // Template tag overloads (shared by both paths, delegate to TagId/Bitset
    // versions defined above).
    // -----------------------------------------------------------------------
    template<typename TEnum, std::enable_if_t<std::is_enum_v<TEnum>, int> = 0>
    auto &whereHasTag(const TEnum tag_enum) {
        return whereHasTag(static_cast<TagId>(tag_enum));
    }

    template<auto TagEnum,
             std::enable_if_t<std::is_enum_v<decltype(TagEnum)>, int> = 0>
    auto &whereHasTag() {
        return whereHasTag(static_cast<TagId>(TagEnum));
    }

    template<typename TEnum, std::enable_if_t<std::is_enum_v<TEnum>, int> = 0>
    auto &whereHasAllTags(const TEnum tag_enum) {
        return whereHasTag(static_cast<TagId>(tag_enum));
    }

    template<auto TagEnum,
             std::enable_if_t<std::is_enum_v<decltype(TagEnum)>, int> = 0>
    auto &whereHasAllTags() {
        TagBitset mask;
        mask.set(static_cast<TagId>(TagEnum));
        return whereHasAllTags(mask);
    }

    template<typename TEnum, std::enable_if_t<std::is_enum_v<TEnum>, int> = 0>
    auto &whereHasAnyTag(const TEnum tag_enum) {
        TagBitset mask;
        mask.set(static_cast<TagId>(tag_enum));
        return whereHasAnyTag(mask);
    }

    template<auto TagEnum,
             std::enable_if_t<std::is_enum_v<decltype(TagEnum)>, int> = 0>
    auto &whereHasAnyTag() {
        TagBitset mask;
        mask.set(static_cast<TagId>(TagEnum));
        return whereHasAnyTag(mask);
    }

    template<typename TEnum, std::enable_if_t<std::is_enum_v<TEnum>, int> = 0>
    auto &whereHasNoTags(const TEnum tag_enum) {
        TagBitset mask;
        mask.set(static_cast<TagId>(tag_enum));
        return whereHasNoTags(mask);
    }

    template<auto TagEnum,
             std::enable_if_t<std::is_enum_v<decltype(TagEnum)>, int> = 0>
    auto &whereHasNoTags() {
        TagBitset mask;
        mask.set(static_cast<TagId>(TagEnum));
        return whereHasNoTags(mask);
    }

    struct UnderlyingOptions {
        bool stop_on_first = false;
    };

    [[nodiscard]] bool has_values() const {
        // If we've already materialized results, don't re-run.
        if (ran_query) return !ents.empty();
        return !run_query({.stop_on_first = true}).empty();
    }

    [[nodiscard]] bool is_empty() const { return !has_values(); }

    [[nodiscard]] RefEntities values_ignore_cache(
        const UnderlyingOptions options) const {
        ents = run_query(options);
        ran_query = true;
        return ents;
    }

    [[nodiscard]] RefEntities gen() const {
        if (!ran_query) return values_ignore_cache({});
        return ents;
    }

    // Materializes into caller-owned scratch (not lazy).
    RefEntities &gen_into(RefEntities &scratch) const {
        run_query_into({}, scratch);
        return scratch;
    }

    template<typename Fn>
    void for_each(Fn &&fn) const {
        for (Entity &entity : gen()) {
            std::invoke(std::forward<Fn>(fn), entity);
        }
    }

    // Like for_each() but visits entities without materializing a RefEntities
    // vector. An orderby needs the full set, so delegate to gen() in that case.
    template<typename Fn>
    void for_each_stream(Fn &&fn) const {
        if (orderby) {
            for (Entity &entity : gen()) {
                std::invoke(std::forward<Fn>(fn), entity);
            }
            return;
        }
        for (const auto &e_ptr : pool()) {
            if (!e_ptr) continue;
            Entity &e = *e_ptr;
            if (passes(e, 0, mods.size())) std::invoke(fn, e);
        }
    }

    template<typename Component>
    [[nodiscard]] std::vector<std::reference_wrapper<Component>> gen_as()
        const {
        const auto results = gen();
        std::vector<std::reference_wrapper<Component>> components;
        components.reserve(results.size());
        for (Entity &entity : results) {
            components.push_back(std::ref(entity.get<Component>()));
        }
        return components;
    }

    [[nodiscard]] RefEntities gen_with_options(
        const UnderlyingOptions options) const {
        if (!ran_query) return values_ignore_cache(options);
        return ents;
    }

    [[nodiscard]] OptEntity gen_first() const {
        // Avoid calling has_values() here; that would run the query twice.
        const auto values = run_query({.stop_on_first = true});
        if (values.empty()) return {};
        return values[0];
    }

    [[nodiscard]] Entity &gen_first_enforce() const {
        const auto values = run_query({.stop_on_first = true});
        if (values.empty()) {
            // Not just log_error: this library's own log_error is a plain
            // fprintf (and a no-op without <format>), so without the abort we
            // return a reference into an empty vector. A consumer whose
            // log_error does crash loses nothing.
            log_error("tried to use gen_first_enforce, but found no values");
            std::abort();
        }
        return values[0];
    }

    template<typename Component>
    [[nodiscard]] Component &gen_first_as() const {
        return gen_first_enforce().template get<Component>();
    }

    // Argmin/argmax by projected key: O(n), no sort, first extreme wins ties.
    template<typename KeyFn>
    [[nodiscard]] OptEntity gen_min_by(KeyFn &&key_fn) const {
        return gen_extreme_by(std::forward<KeyFn>(key_fn), std::less<>{});
    }

    template<typename KeyFn>
    [[nodiscard]] OptEntity gen_max_by(KeyFn &&key_fn) const {
        return gen_extreme_by(std::forward<KeyFn>(key_fn), std::greater<>{});
    }

    [[nodiscard]] std::optional<int> gen_first_id() const {
        auto opt = gen_first();
        if (!opt) return {};
        return opt.asE().id;
    }

    // Generate stable handles for the current result set.
    // This is useful for storing long-lived references without keeping
    // pointers.
    [[nodiscard]] std::vector<EntityHandle> gen_handles() const {
        const auto results = gen();
        std::vector<EntityHandle> handles;
        handles.reserve(results.size());
        for (Entity &ent : results) {
            handles.push_back(EntityHelper::handle_for(ent));
        }
        return handles;
    }

    // Generate the first stable handle for this query (if any).
    // Returns empty if the query returns no entities or if the entity does not
    // have a valid handle (e.g., temp pre-merge).
    [[nodiscard]] std::optional<EntityHandle> gen_first_handle() const {
        auto opt = gen_first();
        if (!opt) return {};
        EntityHandle h = EntityHelper::handle_for(opt.asE());
        if (h.is_invalid()) return {};
        return h;
    }

    [[nodiscard]] size_t gen_count() const {
        if (ran_query) return ents.size();
        // Ordered queries keep the materializing path: post-sort mods are
        // stateful and order-sensitive.
        if (orderby) return values_ignore_cache({}).size();
        size_t n = 0;
        for_each_stream([&n](const Entity &) { ++n; });
        return n;
    }

    [[nodiscard]] std::vector<int> gen_ids() const {
        const auto results = ran_query ? ents : values_ignore_cache({});
        std::vector<int> ids;
        std::transform(results.begin(), results.end(), std::back_inserter(ids),
                       [](const Entity &ent) -> int { return ent.id; });
        return ids;
    }

    [[nodiscard]] OptEntity gen_random() const {
        const auto results = gen();
        if (results.empty()) {
            return {};
        }
#if AFTER_HOURS_RANDOM_ENABLED
        // Seedable + unbiased via RandomEngine (empty handled above).
        size_t random_index =
            static_cast<size_t>(RandomEngine::get().get_index(results));
#else
        size_t random_index = detail::query_random_index(results.size());
#endif
        return results[random_index];
    }

    template<typename RngFunc>
    [[nodiscard]] OptEntity gen_random(RngFunc &&rng_func) const {
        const auto results = gen();
        if (results.empty()) {
            return {};
        }
        size_t random_index = rng_func(results.size());
        if (random_index >= results.size()) {
            return {};
        }
        return results[random_index];
    }

    struct QueryOptions {
        bool force_merge = false;
        bool ignore_temp_warning = false;
    };

    EntityQuery(const QueryOptions &options = {}
#if defined(AFTER_HOURS_DEBUG)
                ,
                const std::source_location location =
                    std::source_location::current()
#endif
                )
        : EntityQuery(EntityHelper::get_default_collection(), options
#if defined(AFTER_HOURS_DEBUG)
                      ,
                      location
#endif
                      ) {
    }

    explicit EntityQuery(EntityCollection &collection,
                         const QueryOptions &options = {}
#if defined(AFTER_HOURS_DEBUG)
                         ,
                         const std::source_location location =
                             std::source_location::current()
#endif
                         )
        : entities(init_entities_ref(collection, options)),
          source(&collection),
          source_temp_empty(collection.get_temp().empty()) {
        const size_t size = collection.get_temp().size();
        if (size == 0) return;

        if (!options.force_merge && !options.ignore_temp_warning) {
            const auto &temp_entities = collection.get_temp();
            const size_t num_to_print =
                std::min(size_t(10), temp_entities.size());

            for (size_t i = 0; i < num_to_print; ++i) {
                const auto &entity = temp_entities[i];
                if (entity) {
                    log_warn("  temp entity {}: id={}, cleanup={}", i,
                             entity->id, entity->cleanup);
                } else {
                    log_warn("  temp entity {}: null", i);
                }
            }
#if defined(AFTER_HOURS_DEBUG)
            const char *file =
                location.file_name() ? location.file_name() : "<unknown>";
            const char *base = file;
            for (const char *p = file; *p; ++p) {
                if (*p == '/' || *p == '\\') base = p + 1;
            }
            log_error("query will miss {} ents in temp (query at {}:{} in {})",
                      size, base, location.line(),
                      location.function_name());
#else
            log_error("query will miss {} ents in temp", size);
#endif
        }
    }
    explicit EntityQuery(const Entities &entsIn) : entities(entsIn) {}

   private:
    const Entities &entities;
    // Only set when built from a collection, so the raw-vector ctor never
    // takes a shortcut that assumes one.
    const EntityCollection *source = nullptr;
    // A shortcut may only answer from the slot table when the scan would have
    // seen the same entities. The slot table includes temp; `entities` does
    // not, so a pending temp entity makes the two disagree.
    bool source_temp_empty = true;
    // A candidate set to walk instead of the whole collection. Empty-but-set
    // means "provably nothing matches", which is different from unset.
    mutable std::optional<Entities> seed;

    std::array<std::uint16_t, 4> required_ids{};
    std::uint8_t required_count = 0;
    void note_required(const ComponentID id) {
        if (id > 0xFFFF) return;
        const auto short_id = static_cast<std::uint16_t>(id);
        for (std::uint8_t i = 0; i < required_count; i++)
            if (required_ids[i] == short_id) return;
        if (required_count < required_ids.size())
            required_ids[required_count++] = short_id;
    }

    const Entities &pool() const {
        if (seed) return *seed;
        if (required_count && source && source_temp_empty) {
            if (required_count == 1)
                return source->membership_for(required_ids[0]);
            seed = source->membership_candidates(std::vector<ComponentID>(
                required_ids.begin(),
                required_ids.begin() + required_count));
            return *seed;
        }
        return entities;
    }

    // Helper to initialize the entities reference in the constructor.
    // If force_merge is requested, merge first, then return the (now-updated)
    // reference. Otherwise just return the current entities.
    static const Entities &init_entities_ref(EntityCollection &collection,
                                             const QueryOptions &options) {
        if (options.force_merge && !collection.get_temp().empty()) {
            collection.merge_entity_arrays();
        }
        return collection.get_entities();
    }

    std::optional<OrderByFn> orderby;
    // How many mods were registered before the orderby; they run before the
    // sort.
    std::optional<size_t> orderby_index;

    // One step of the chain, in chain order. A limit keeps its amount and
    // counter here rather than inside a lambda, because recognising a
    // terminal ordered take(n) means being able to see that a step is a
    // limit at all; hidden in a capture, the pipeline could only run it.
    struct Mod {
        FilterFn fn;
        std::shared_ptr<Modification> modification;
        std::optional<int> limit;
        mutable int taken = 0;
    };
    std::vector<Mod> mods;
    mutable RefEntities ents;
    mutable bool ran_query = false;

    TReturn &add_limit(const int amount) {
        mods.push_back(Mod{.limit = amount});
        return static_cast<TReturn &>(*this);
    }

    // Runs mods[begin, end) in order, short-circuiting like the streaming pass.
    [[nodiscard]] bool passes(const Entity &e, size_t begin, size_t end) const {
        for (size_t i = begin; i < end; i++) {
            const Mod &mod = mods[i];
            if (mod.limit) {
                // >= so take(n) yields exactly n, and take(0) or less
                // yields nothing.
                if (mod.taken >= *mod.limit) return false;
                mod.taken++;
            } else if (mod.modification) {
                if (!(*mod.modification)(e)) return false;
            } else if (!mod.fn(e)) {
                return false;
            }
        }
        return true;
    }

    // How many the steps after the sort keep, when those steps are only
    // limits. Any filter back there can reject the best candidates, and
    // then the answer lives further down a list nobody has sorted yet, so
    // that shape gets the full sort it always got. Several limits keep the
    // fewest any of them allows, which is what running them in order does.
    [[nodiscard]] std::optional<size_t> terminal_limit(size_t pre_sort) const {
        if (pre_sort >= mods.size()) return std::nullopt;
        size_t keep = static_cast<size_t>(-1);
        for (size_t i = pre_sort; i < mods.size(); i++) {
            if (!mods[i].limit) return std::nullopt;
            const int amount = *mods[i].limit;
            keep = std::min(keep, amount <= 0
                                      ? size_t{0}
                                      : static_cast<size_t>(amount));
        }
        return keep;
    }

    // Strict comparison, so an equal key never displaces the incumbent.
    template<typename KeyFn, typename Cmp>
    [[nodiscard]] OptEntity gen_extreme_by(KeyFn &&key_fn, Cmp cmp) const {
        using Key = std::decay_t<std::invoke_result_t<KeyFn &, const Entity &>>;

        if (orderby) {
            // The key decides the winner, so the sort is dead work -- and any
            // mod placed after it runs here in iteration order, not sorted
            // order.
            log_warn("gen_min_by/gen_max_by ignores the orderBy on this query");
        }

        Entity *best = nullptr;
        std::optional<Key> best_key;

        for (const auto &e_ptr : pool()) {
            if (!e_ptr) continue;
            Entity &e = *e_ptr;
            if (!passes(e, 0, mods.size())) continue;

            Key key = std::invoke(key_fn, static_cast<const Entity &>(e));
            if (!best_key || cmp(key, *best_key)) {
                best_key = std::move(key);
                best = &e;
            }
        }

        if (!best) return {};
        return *best;
    }

    RefEntities run_query(const UnderlyingOptions options) const {
        RefEntities out;
        run_query_into(options, out);
        return out;
    }

    void run_query_into(const UnderlyingOptions options,
                        RefEntities &out) const {
        out.clear();
        // Fast path: if we only need to know whether *any* entity matches (or
        // to return the first match), we can short-circuit as long as we aren't
        // ordering results. No upfront allocation needed.
        if (options.stop_on_first && !orderby) {
            for (const auto &e_ptr : pool()) {
                if (!e_ptr) continue;
                const Entity &e = *e_ptr;
                if (passes(e, 0, mods.size())) {
                    out.push_back(const_cast<Entity &>(e));
                    return;
                }
            }
            return;
        }

        // One ordered result needs the minimum, not a sorted list. Only when
        // nothing filters after the sort: a post-sort mod can reject the
        // minimum, and then the answer is the next one, which min_element
        // cannot give.
        const bool filters_after_sort =
            orderby_index.has_value() && *orderby_index < mods.size();
        if (options.stop_on_first && orderby && !filters_after_sort) {
            RefEntities candidates;
            candidates.reserve(pool().size() / 2);
            for (const auto &e_ptr : pool()) {
                if (!e_ptr) continue;
                Entity &e = *e_ptr;
                if (passes(e, 0, mods.size())) candidates.push_back(e);
            }
            if (candidates.empty()) return;
            auto best = std::min_element(
                candidates.begin(), candidates.end(),
                [&](const Entity &a, const Entity &b) {
                    return (*orderby)(a, b);
                });
            out.push_back(*best);
            return;
        }

        out.reserve(mods.empty() ? pool().size() : pool().size() / 2);

        // Mods registered before the orderby filter the scan; the rest run
        // after the sort, so each operation applies at its position in the
        // chain.
        const size_t pre_sort = orderby_index.value_or(mods.size());

        for (const auto &e_ptr : pool()) {
            if (!e_ptr) continue;
            Entity &e = *e_ptr;
            if (passes(e, 0, pre_sort)) out.push_back(e);
        }

        // An ordered take(n) only needs its first n in order. Sorting the
        // tail as well was the entire cost of asking for the ten nearest of
        // anything.
        //
        // Ties are what makes this need care. std::sort leaves equivalent
        // elements wherever it likes, which was tolerable while the whole
        // list came back and stops being tolerable at a take(n) boundary:
        // which tied entities made the cut would depend on the algorithm,
        // and gen_first() already disagreed with gen().front() about them.
        // Ties now keep iteration order everywhere, which is the rule
        // gen_min_by() always had. Sorting positions and letting the
        // position settle a tie gives every path below the same list, and it
        // costs far fewer comparisons than stable_sort does. Equivalence can
        // only be seen by asking both ways, so a comparison may run twice;
        // it already had to be a strict weak ordering, and now it also has
        // to be pure.
        //
        // partial_sort only pays when the prefix is small. Asking it for
        // half the list does more comparisons than sorting, so a large take
        // sorts and truncates instead.
        if (orderby && out.size() > 1) {
            const auto keep = terminal_limit(pre_sort);
            const size_t n = keep ? std::min(*keep, out.size()) : out.size();
            if (n == 0) {
                out.clear();
                return;
            }
            std::vector<size_t> positions(out.size());
            for (size_t i = 0; i < out.size(); i++) positions[i] = i;
            const auto before = [&](size_t i, size_t j) {
                const Entity &a = out[i];
                const Entity &b = out[j];
                if ((*orderby)(a, b)) return true;
                if ((*orderby)(b, a)) return false;
                return i < j;
            };
            if (keep && n * 4 <= out.size()) {
                std::partial_sort(positions.begin(),
                                  positions.begin() + static_cast<long>(n),
                                  positions.end(), before);
            } else {
                std::sort(positions.begin(), positions.end(), before);
            }
            RefEntities ordered;
            ordered.reserve(n);
            for (size_t i = 0; i < n; i++)
                ordered.push_back(out[positions[i]]);
            out = std::move(ordered);
            // A terminal limit is satisfied by the prefix above. Running
            // its counter as well would only spend it.
            if (keep) return;
        } else if (orderby) {
            // One candidate or none still has to respect take(0).
            if (const auto keep = terminal_limit(pre_sort)) {
                if (*keep == 0) out.clear();
                return;
            }
        }

        if (pre_sort < mods.size()) {
            size_t kept = 0;
            for (size_t i = 0; i < out.size(); i++) {
                if (passes(out[i], pre_sort, mods.size())) out[kept++] = out[i];
            }
            out.erase(out.begin() + static_cast<long>(kept), out.end());
        }
    }
};
}  // namespace afterhours
