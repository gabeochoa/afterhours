#pragma once

// Random plugin.
//
// Convenience enabler: this header defines AFTER_HOURS_ENABLE_RANDOM, which
// config.h maps to the seedable-random core paths (Library::get_random_match,
// EntityQuery::gen_random). Because core headers are `#pragma once`, the define
// must land before they are first parsed -- include this at the very top of your
// PCH / afterhours include list.
//
// ODR: Library and EntityQuery are templates; their bodies must be identical in
// every TU. If some TUs see this and others don't, that's an ODR violation. For
// robust, order-independent enablement -- especially multi-TU builds without a
// shared PCH -- prefer the build flag -DAFTER_HOURS_ENABLE_RANDOM (config.h
// reads it either way). This header is the convenient path, not the safe-anywhere
// one.
#ifndef AFTER_HOURS_ENABLE_RANDOM
#define AFTER_HOURS_ENABLE_RANDOM
#endif

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "../core/base_component.h"
#include "../developer.h"
#include "../ecs.h"
#include "../random_engine.h"

namespace afterhours {

// Ties the global RandomEngine into the ECS lifecycle and surfaces the run seed
// as a singleton component (so it is visible / serializable per run). Seeded
// random itself lives in RandomEngine; call random_plugin::set_seed() once at
// run start for a reproducible sequence.
struct random_plugin : developer::Plugin {
  struct HasRandomSeed : BaseComponent {
    std::string seed;
  };

  static void set_seed(const std::string &seed) {
    RandomEngine::get().set_seed(seed);
    if (auto *state = EntityHelper::get_singleton_cmp<HasRandomSeed>())
      state->seed = seed;
  }

  static void add_singleton_components(Entity &entity) {
    entity.addComponent<HasRandomSeed>();
    EntityHelper::registerSingleton<HasRandomSeed>(entity);
  }

  static void enforce_singletons(SystemManager &sm) {
    sm.register_update_system(
        std::make_unique<developer::EnforceSingleton<HasRandomSeed>>());
  }

  // No per-frame work; RNG is pull-based.
  static void register_update_systems(SystemManager &) {}
};

struct RandomPlugin {
  std::string seed{};

  void install(PluginContext &ctx) const {
    const bool existed =
        ctx.collection.has_singleton<random_plugin::HasRandomSeed>();
    auto &state = ctx.ensure_singleton<random_plugin::HasRandomSeed>();
    if (!existed && !seed.empty()) {
      state.seed = seed;
      RandomEngine::get().set_seed(seed);
    }
  }
};
static_assert(InstallablePlugin<RandomPlugin>);

namespace random {

// Ineligible and zero-weight items leave the total too, so adding a
// gated event doesn't shift low-tier sequences.
template <typename T, typename Weight, typename Eligible>
[[nodiscard]] std::optional<std::size_t>
weighted_index(RNGStream &rng, std::span<const T> items, Weight weight,
               Eligible eligible) {
  std::int64_t total = 0;
  for (const auto &item : items)
    if (eligible(item) && weight(item) > 0) total += weight(item);
  if (total == 0) return std::nullopt;
  if (total > std::numeric_limits<int>::max()) {
    log_error("weighted_index: total weight {} is too large", total);
    return std::nullopt;
  }
  int roll = rng.get_int(0, static_cast<int>(total) - 1);
  for (std::size_t i = 0; i < items.size(); ++i) {
    if (!eligible(items[i]) || weight(items[i]) <= 0) continue;
    roll -= weight(items[i]);
    if (roll < 0) return i;
  }
  return std::nullopt; // unreachable unless a callback changed its answer
}

template <typename T, typename Weight, typename Eligible>
[[nodiscard]] std::optional<T> weighted_pick(RNGStream &rng,
                                             std::span<const T> items,
                                             Weight weight,
                                             Eligible eligible) {
  auto index = weighted_index(rng, items, weight, eligible);
  if (!index) return std::nullopt;
  return items[*index];
}

template <typename T, typename Weight>
[[nodiscard]] std::optional<T>
weighted_pick(RNGStream &rng, std::span<const T> items, Weight weight) {
  return weighted_pick(rng, items, weight, [](const T &) { return true; });
}

// Draws without replacement, then refills. Duplicates in the bag are
// how you weight it.
template <typename T> struct ShuffleBag {
  ShuffleBag() = default;
  explicit ShuffleBag(std::vector<T> items) : items(std::move(items)) {}

  [[nodiscard]] std::optional<T> draw(RNGStream &rng) {
    if (items.empty()) return std::nullopt;
    if (remaining_items.empty()) refill(rng);
    T picked = std::move(remaining_items.back());
    remaining_items.pop_back();
    last = picked;
    return picked;
  }

  [[nodiscard]] std::size_t remaining() const { return remaining_items.size(); }
  [[nodiscard]] std::size_t size() const { return items.size(); }
  void reset() {
    remaining_items.clear();
    last.reset();
  }

private:
  void refill(RNGStream &rng) {
    remaining_items = items;
    for (std::size_t i = remaining_items.size(); i > 1; --i)
      std::swap(remaining_items[i - 1],
                remaining_items[static_cast<std::size_t>(
                    rng.get_int(0, static_cast<int>(i) - 1))]);
    // The seam shouldn't repeat either, when the bag allows it.
    if constexpr (std::equality_comparable<T>) {
      if (last && remaining_items.size() > 1 &&
          remaining_items.back() == *last)
        for (std::size_t i = 0; i + 1 < remaining_items.size(); ++i)
          if (!(remaining_items[i] == *last)) {
            std::swap(remaining_items[i], remaining_items.back());
            break;
          }
    }
  }

  std::vector<T> items;
  std::vector<T> remaining_items;
  std::optional<T> last;
};

} // namespace random

} // namespace afterhours
