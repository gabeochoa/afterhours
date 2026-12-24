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

#include <charconv>
#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../core/base_component.h"
#include "../core/hash.h"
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

  // Named RNG streams owned by one world, for games where the shop drawing a
  // card shouldn't change what the battle rolls next.
  //
  // Each stream is an ordinary RNGStream created on first use. Its seed comes
  // only from the master seed and its own name (see derive_seed), never from
  // how many streams already exist or the order code asked for them, so adding
  // a "loot" stream in a later build leaves "shop" and "battle" exactly where
  // they were. The global RandomEngine doesn't move: installing this component
  // touches neither it nor HasRandomSeed.
  //
  // save() writes the master seed plus every stream created so far, in name
  // order, with the full engine state RNGStream::save already produces.
  // load() replaces the whole set, and only once the whole text has parsed:
  //
  //   - A name in the save stays, even if this build never asks for it, so a
  //     save that round-trips through an older build doesn't lose streams.
  //   - A name missing from the save is missing after the load too. The first
  //     stream(name) for it derives a fresh stream from the restored master
  //     seed, which is how a stream added after the save was written behaves.
  //     Live state from before the load is never kept for a missing name,
  //     because a replay has to mean the saved world.
  //
  // Like the rest of a collection, one component isn't safe to draw from on
  // several threads at once. Separate worlds each own theirs.
  struct HasRngStreams : BaseComponent {
    HasRngStreams() : master(std::random_device{}()) {}
    explicit HasRngStreams(std::uint32_t master_seed) : master(master_seed) {}
    // Hashes the string the way RNGStream does, so one run seed string means
    // the same master seed everywhere it's used.
    explicit HasRngStreams(const std::string &master_seed)
        : master(RNGStream(master_seed).get_seed()) {}

    // The seed of the stream called `name` under `master_seed`. FNV-1a 64
    // (core_hash, the checksum snapshots already use) over a domain string,
    // the master seed little-endian, and the name bytes, then the splitmix64
    // finalizer and the high half. FNV alone leaves similar names with
    // similar hashes, and mt19937 seeding doesn't promise to scatter those.
    // This is a save format: changing any of it reshuffles every stream in
    // every existing save that hasn't created that stream yet, which is why
    // the test pins derived values.
    [[nodiscard]] static std::uint32_t derive_seed(std::uint32_t master_seed,
                                                   std::string_view name) {
      std::string bytes = "afterhours-rng-stream/1";
      bytes.push_back('\0');
      for (int i = 0; i < 4; ++i)
        bytes.push_back(static_cast<char>((master_seed >> (8 * i)) & 0xFFu));
      bytes += name;
      std::uint64_t h = core_hash(
          {reinterpret_cast<const std::uint8_t *>(bytes.data()), bytes.size()});
      h ^= h >> 30;
      h *= 0xbf58476d1ce4e5b9ull;
      h ^= h >> 27;
      h *= 0x94d049bb133111ebull;
      h ^= h >> 31;
      return static_cast<std::uint32_t>(h >> 32);
    }

    [[nodiscard]] std::uint32_t master_seed() const { return master; }

    // A new master seed is a new run, so every existing stream goes with it.
    void set_master_seed(std::uint32_t master_seed) {
      master = master_seed;
      named.clear();
    }
    void set_master_seed(const std::string &seed) {
      set_master_seed(RNGStream(seed).get_seed());
    }

    // The stream called `name`, derived and kept on first use. Names are
    // bytes, not identifiers: spaces, newlines, and '=' all survive a save.
    // The reference stays valid until load() or set_master_seed() replaces
    // the set, since streams live in a map rather than a vector.
    RNGStream &stream(std::string_view name) {
      if (name.empty())
        throw std::invalid_argument("HasRngStreams: a stream needs a name");
      if (const auto it = named.find(name); it != named.end())
        return it->second;
      return named
          .emplace(std::string(name), RNGStream(derive_seed(master, name)))
          .first->second;
    }

    // Looking without creating. save() only writes streams that exist, so a
    // probe must not be what brings one into being.
    [[nodiscard]] RNGStream *find(std::string_view name) {
      const auto it = named.find(name);
      return it == named.end() ? nullptr : &it->second;
    }
    [[nodiscard]] const RNGStream *find(std::string_view name) const {
      const auto it = named.find(name);
      return it == named.end() ? nullptr : &it->second;
    }
    [[nodiscard]] bool has(std::string_view name) const {
      return find(name) != nullptr;
    }
    [[nodiscard]] std::vector<std::string> names() const {
      std::vector<std::string> out;
      out.reserve(named.size());
      for (const auto &[name, stream] : named) {
        (void)stream;
        out.push_back(name);
      }
      return out;
    }

    [[nodiscard]] std::string save() const {
      std::string out = "afterhours-rng-streams/1\n";
      out += std::to_string(master);
      out += '\n';
      out += std::to_string(named.size());
      out += '\n';
      for (const auto &[name, stream] : named) {
        append_token(out, name);
        append_token(out, stream.save());
      }
      return out;
    }

    // False leaves this component exactly as it was.
    bool load(std::string_view text) {
      std::string_view rest = text, line;
      if (!read_line(rest, line) || line != "afterhours-rng-streams/1")
        return false;
      if (!read_line(rest, line))
        return false;
      const auto saved_master = parse_u64(line);
      if (!saved_master || *saved_master > 0xFFFFFFFFull)
        return false;
      if (!read_line(rest, line))
        return false;
      const auto count = parse_u64(line);
      if (!count)
        return false;

      std::map<std::string, RNGStream, std::less<>> loaded;
      for (std::uint64_t i = 0; i < *count; ++i) {
        std::string_view name, state;
        if (!read_token(rest, name) || !read_token(rest, state))
          return false;
        if (name.empty() || loaded.contains(name))
          return false;
        auto stream = RNGStream::load(state);
        if (!stream)
          return false;
        loaded.emplace(std::string(name), *stream);
      }
      if (!rest.empty())
        return false;

      master = static_cast<std::uint32_t>(*saved_master);
      named = std::move(loaded);
      return true;
    }

  private:
    // Length-prefixed, the way snapshot tokens already are, because a stream
    // name can hold any byte a delimiter would need escaping for.
    static void append_token(std::string &out, std::string_view value) {
      out += std::to_string(value.size());
      out += ':';
      out += value;
    }
    static std::optional<std::uint64_t> parse_u64(std::string_view text) {
      if (text.empty())
        return std::nullopt;
      std::uint64_t value = 0;
      const auto r =
          std::from_chars(text.data(), text.data() + text.size(), value);
      if (r.ec != std::errc{} || r.ptr != text.data() + text.size())
        return std::nullopt;
      return value;
    }
    static bool read_line(std::string_view &rest, std::string_view &line) {
      const auto newline = rest.find('\n');
      if (newline == std::string_view::npos)
        return false;
      line = rest.substr(0, newline);
      rest.remove_prefix(newline + 1);
      return true;
    }
    static bool read_token(std::string_view &rest, std::string_view &token) {
      const auto colon = rest.find(':');
      if (colon == std::string_view::npos)
        return false;
      const auto length = parse_u64(rest.substr(0, colon));
      if (!length || *length > rest.size() - colon - 1)
        return false;
      token = rest.substr(colon + 1, static_cast<std::size_t>(*length));
      rest.remove_prefix(colon + 1 + static_cast<std::size_t>(*length));
      return true;
    }

    std::uint32_t master;
    std::map<std::string, RNGStream, std::less<>> named;
  };

  static void set_seed(const std::string &seed) {
    RandomEngine::get().set_seed(seed);
    if (auto *state = EntityHelper::get_singleton_cmp<HasRandomSeed>())
      state->seed = seed;
  }

  // Query helpers, so a system doesn't repeat the singleton lookup. The
  // overloads without a collection read the collection bound to this thread,
  // which is what makes them follow a ScopedCollection into another world.
  // Null means that world never installed the component; asking isn't what
  // installs it, and the check comes first because get_singleton_cmp warns
  // about a missing singleton.
  static HasRngStreams *streams(EntityCollection &collection) {
    return collection.has_singleton<HasRngStreams>()
               ? collection.get_singleton_cmp<HasRngStreams>()
               : nullptr;
  }
  static HasRngStreams *streams() {
    return streams(EntityHelper::get_default_collection());
  }
  static RNGStream *stream(EntityCollection &collection,
                           std::string_view name) {
    HasRngStreams *owned = streams(collection);
    return owned ? &owned->stream(name) : nullptr;
  }
  static RNGStream *stream(std::string_view name) {
    return stream(EntityHelper::get_default_collection(), name);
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

// Separate from RandomPlugin on purpose. A game that only wanted the run seed
// shouldn't gain a component, and one that wants named streams shouldn't have
// its global RandomEngine reseeded as a side effect. Install both if you want
// both; give them the same seed string and they agree on the master seed.
struct RngStreamsPlugin {
  // Nothing means a random_device master seed, the way an unseeded RNGStream
  // behaves. Saves still restore exactly, because the master seed travels.
  std::optional<std::string> master_seed{};

  void install(PluginContext &ctx) const {
    if (master_seed)
      ctx.ensure_singleton<random_plugin::HasRngStreams>(*master_seed);
    else
      ctx.ensure_singleton<random_plugin::HasRngStreams>();
  }
};
static_assert(InstallablePlugin<RngStreamsPlugin>);

} // namespace afterhours
