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

  // Load replaces the whole set; missing names derive fresh on first use.
  struct HasRngStreams : BaseComponent {
    HasRngStreams() : master(std::random_device{}()) {}
    explicit HasRngStreams(std::uint32_t master_seed) : master(master_seed) {}
    explicit HasRngStreams(const std::string &master_seed)
        : master(RNGStream(master_seed).get_seed()) {}

    // A save format: changing this reshuffles streams saves haven't created.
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

    void set_master_seed(std::uint32_t master_seed) {
      master = master_seed;
      named.clear();
    }
    void set_master_seed(const std::string &seed) {
      set_master_seed(RNGStream(seed).get_seed());
    }

    // The reference stays valid until load() or set_master_seed().
    RNGStream &stream(std::string_view name) {
      if (name.empty())
        throw std::invalid_argument("HasRngStreams: a stream needs a name");
      if (const auto it = named.find(name); it != named.end())
        return it->second;
      return named
          .emplace(std::string(name), RNGStream(derive_seed(master, name)))
          .first->second;
    }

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
      const auto saved_master = read_u64_line(rest);
      const auto count = read_u64_line(rest);
      if (!saved_master || *saved_master > 0xFFFFFFFFull || !count)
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
    // Names can hold any byte, so tokens are length-prefixed.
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
    static std::optional<std::uint64_t> read_u64_line(std::string_view &rest) {
      std::string_view line;
      return read_line(rest, line) ? parse_u64(line) : std::nullopt;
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

  // Check first: get_singleton_cmp warns about a missing singleton.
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

struct RngStreamsPlugin {
  // Nothing means a random_device master seed.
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
