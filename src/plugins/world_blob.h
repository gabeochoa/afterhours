#pragma once

// A whole entity collection as one byte blob, for save slots and network
// sync. The component tuple is the schema: the blob carries its checksum
// and the game's schema version, and decode refuses a mismatch instead of
// reading one layout as another. Migration between versions isn't here;
// that envelope is a separate, game-owned decision.

#include <algorithm>
#include <array>
#include <bit>
#include <bitset>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

#include "../compression.h"
#include "../core/hash.h"
#include "../ecs.h"

namespace afterhours::world_blob {

// Non-intrusive codec for a type you can't add serialize_blob to. Games
// specialize this; the primary template stays undefined on purpose.
template <typename T> struct Codec;

struct Options {
  // Bump this whenever a component's fields change. The tuple checksum
  // catches components appearing, vanishing or moving, and it can't see
  // inside one.
  std::uint32_t schema_version = 1;
  std::size_t max_payload_bytes = std::size_t{64} << 20;
  std::function<bool(const Entity &)> is_static;
  std::function<void(EntityCollection &)> fixup;
};

enum class DecodeError {
  None,
  Corrupt,
  VersionMismatch,
  SchemaMismatch,
  TooLarge,
  MissingStaticPredicate,
};

struct DecodeResult {
  DecodeError error = DecodeError::None;
  std::string message;
  bool dynamic_only = false;
  std::size_t entities = 0;

  [[nodiscard]] bool ok() const { return error == DecodeError::None; }
  explicit operator bool() const { return ok(); }
};

namespace detail {
template <typename Archive, typename T>
bool serialize_value(Archive &archive, T &value);
}

struct Writer {
  static constexpr bool READING = false;
  std::vector<std::uint8_t> bytes;

  void raw(std::span<const std::uint8_t> data) {
    bytes.insert(bytes.end(), data.begin(), data.end());
  }
  template <typename... Ts> bool operator()(Ts &...values) {
    return (detail::serialize_value(*this, values) && ...);
  }
};

struct Reader {
  static constexpr bool READING = true;
  std::span<const std::uint8_t> data;
  std::size_t pos = 0;

  [[nodiscard]] std::size_t remaining() const { return data.size() - pos; }
  std::optional<std::span<const std::uint8_t>> take(std::size_t n) {
    if (n > remaining())
      return std::nullopt;
    auto out = data.subspan(pos, n);
    pos += n;
    return out;
  }
  template <typename... Ts> bool operator()(Ts &...values) {
    return (detail::serialize_value(*this, values) && ...);
  }
};

template <typename Archive, typename T>
concept HasSerializeBlob = requires(Archive &a, T &t) {
  { T::serialize_blob(a, t) } -> std::convertible_to<bool>;
};

template <typename Archive, typename T>
concept HasCodec = requires(Archive &a, T &t) {
  { Codec<T>::serialize(a, t) } -> std::convertible_to<bool>;
};

template <typename T>
concept BlobComponent =
    std::is_base_of_v<BaseComponent, T> && std::is_default_constructible_v<T> &&
    ((HasSerializeBlob<Writer, T> && HasSerializeBlob<Reader, T>) ||
     (HasCodec<Writer, T> && HasCodec<Reader, T>));

namespace detail {

template <typename T> struct is_vector : std::false_type {};
template <typename T, typename A>
struct is_vector<std::vector<T, A>> : std::true_type {};
template <typename T> struct is_array : std::false_type {};
template <typename T, std::size_t N>
struct is_array<std::array<T, N>> : std::true_type {};
template <typename T> struct is_optional : std::false_type {};
template <typename T> struct is_optional<std::optional<T>> : std::true_type {};
template <typename T> struct is_pair : std::false_type {};
template <typename A, typename B>
struct is_pair<std::pair<A, B>> : std::true_type {};
template <typename T> struct is_bitset : std::false_type {};
template <std::size_t N> struct is_bitset<std::bitset<N>> : std::true_type {};

// Little endian, always. A save written on one machine shouldn't depend
// on that machine's byte order, and positional fields have no names to
// recover from if it does.
template <typename Archive, typename T> bool serialize_unsigned(Archive &a, T &v) {
  if constexpr (Archive::READING) {
    auto bytes = a.take(sizeof(T));
    if (!bytes)
      return false;
    v = 0;
    for (std::size_t i = 0; i < sizeof(T); i++)
      v = static_cast<T>(v | (static_cast<T>((*bytes)[i]) << (8 * i)));
  } else {
    for (std::size_t i = 0; i < sizeof(T); i++)
      a.bytes.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
  }
  return true;
}

template <typename Archive> bool serialize_count(Archive &a, std::size_t &n) {
  std::uint32_t wire = 0;
  if constexpr (Archive::READING) {
    if (!serialize_unsigned(a, wire))
      return false;
    n = wire;
    return true;
  } else {
    if (n > std::numeric_limits<std::uint32_t>::max())
      return false;
    wire = static_cast<std::uint32_t>(n);
    return serialize_unsigned(a, wire);
  }
}

template <typename Archive, typename T>
bool serialize_value(Archive &a, T &v) {
  if constexpr (std::is_same_v<T, EntityHandle>) {
    static_assert(!sizeof(T),
                  "world_blob: EntityHandle doesn't survive a restore, "
                  "because slots and generations are rebuilt. Store the "
                  "EntityID and resolve it through the collection.");
  } else if constexpr (std::is_same_v<T, bool>) {
    std::uint8_t wire = v ? 1 : 0;
    if (!serialize_unsigned(a, wire))
      return false;
    if constexpr (Archive::READING) {
      if (wire > 1)
        return false;
      v = wire != 0;
    }
    return true;
  } else if constexpr (std::is_enum_v<T>) {
    auto wire = static_cast<std::underlying_type_t<T>>(v);
    if (!serialize_value(a, wire))
      return false;
    if constexpr (Archive::READING)
      v = static_cast<T>(wire);
    return true;
  } else if constexpr (std::is_integral_v<T>) {
    auto wire = static_cast<std::make_unsigned_t<T>>(v);
    if (!serialize_unsigned(a, wire))
      return false;
    if constexpr (Archive::READING)
      v = static_cast<T>(wire);
    return true;
  } else if constexpr (std::is_floating_point_v<T>) {
    static_assert(std::numeric_limits<T>::is_iec559 &&
                  (sizeof(T) == 4 || sizeof(T) == 8));
    using Bits = std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>;
    auto wire = std::bit_cast<Bits>(v);
    if (!serialize_unsigned(a, wire))
      return false;
    if constexpr (Archive::READING)
      v = std::bit_cast<T>(wire);
    return true;
  } else if constexpr (std::is_same_v<T, std::string>) {
    std::size_t n = v.size();
    if (!serialize_count(a, n))
      return false;
    if constexpr (Archive::READING) {
      auto bytes = a.take(n);
      if (!bytes)
        return false;
      v.assign(reinterpret_cast<const char *>(bytes->data()), bytes->size());
    } else {
      a.raw({reinterpret_cast<const std::uint8_t *>(v.data()), v.size()});
    }
    return true;
  } else if constexpr (is_vector<T>::value) {
    static_assert(!std::is_same_v<typename T::value_type, bool>,
                  "world_blob: use std::bitset or std::vector<std::uint8_t> "
                  "instead of std::vector<bool>.");
    std::size_t n = v.size();
    if (!serialize_count(a, n))
      return false;
    if constexpr (Archive::READING) {
      // A count can't be trusted just because the payload hashed right,
      // and elements that serialize to nothing aren't bounded by what's
      // left to read.
      if (n > (std::size_t{1} << 24))
        return false;
      v.clear();
      v.reserve(std::min(n, a.remaining() + 16));
      for (std::size_t i = 0; i < n; i++) {
        v.emplace_back();
        if (!serialize_value(a, v.back()))
          return false;
      }
      return true;
    } else {
      for (auto &item : v)
        if (!serialize_value(a, item))
          return false;
      return true;
    }
  } else if constexpr (is_array<T>::value) {
    for (auto &item : v)
      if (!serialize_value(a, item))
        return false;
    return true;
  } else if constexpr (is_optional<T>::value) {
    bool present = v.has_value();
    if (!serialize_value(a, present))
      return false;
    if constexpr (Archive::READING) {
      if (!present) {
        v.reset();
        return true;
      }
      v.emplace();
    }
    return present ? serialize_value(a, *v) : true;
  } else if constexpr (is_pair<T>::value) {
    return serialize_value(a, v.first) && serialize_value(a, v.second);
  } else if constexpr (is_bitset<T>::value) {
    const std::size_t words = (v.size() + 63) / 64;
    if constexpr (Archive::READING)
      v.reset();
    for (std::size_t w = 0; w < words; w++) {
      std::uint64_t word = 0;
      if constexpr (!Archive::READING)
        for (std::size_t b = 0; b < 64 && w * 64 + b < v.size(); b++)
          word |= std::uint64_t{v.test(w * 64 + b)} << b;
      if (!serialize_unsigned(a, word))
        return false;
      if constexpr (Archive::READING) {
        for (std::size_t b = 0; b < 64; b++) {
          if (!((word >> b) & 1))
            continue;
          if (w * 64 + b >= v.size())
            return false;
          v.set(w * 64 + b);
        }
      }
    }
    return true;
  } else if constexpr (HasSerializeBlob<Archive, T>) {
    return T::serialize_blob(a, v);
  } else if constexpr (HasCodec<Archive, T>) {
    return Codec<T>::serialize(a, v);
  } else {
    static_assert(!sizeof(T),
                  "world_blob: no codec for this type. Supported fields are "
                  "fixed-width integers, enums, bool, float, double, "
                  "std::string, std::vector, std::array, std::optional, "
                  "std::pair and std::bitset. Give a struct of your own a "
                  "static serialize_blob(archive, self), or specialize "
                  "world_blob::Codec<T> for a type you don't own.");
    return false;
  }
}

template <typename... Ts> struct unique_types : std::true_type {};
template <typename T, typename... Rest>
struct unique_types<T, Rest...>
    : std::bool_constant<(!std::is_same_v<T, Rest> && ...) &&
                         unique_types<Rest...>::value> {};

inline constexpr std::uint64_t checksum_append(std::uint64_t h,
                                               std::string_view s) {
  for (char c : s)
    h = (h ^ static_cast<std::uint8_t>(c)) * CORE_HASH_PRIME;
  return (h ^ 0) * CORE_HASH_PRIME;
}

} // namespace detail

template <typename Components> struct World;

template <typename... Components> struct World<std::tuple<Components...>> {
  static_assert((BlobComponent<Components> && ...),
                "world_blob: every tuple component needs a "
                "serialize_blob(archive, self) or a world_blob::Codec "
                "specialization, and a default constructor. Components "
                "don't get copied as bytes: BaseComponent has a vptr.");
  static_assert(detail::unique_types<Components...>::value,
                "world_blob: a component appears twice in the tuple");
  static_assert(sizeof...(Components) <= max_num_components);

  static constexpr std::uint32_t VERSION = 1;
  static constexpr std::size_t COUNT = sizeof...(Components);
  static constexpr std::size_t MASK_WORDS = (COUNT + 63) / 64;

  // Type names in tuple order, so adding, deleting, renaming or reordering
  // a component changes the checksum a peer sees.
  static consteval std::uint64_t checksum() {
    std::uint64_t h = CORE_HASH_OFFSET_BASIS;
    h = detail::checksum_append(h, "afterhours.world_blob.v1");
    ((h = detail::checksum_append(h, type_name<Components>())), ...);
    return h;
  }
  static constexpr std::uint64_t CHECKSUM = checksum();

  static std::optional<std::vector<std::uint8_t>>
  encode(EntityCollection &collection, const Options &options = {}) {
    return encode_mode(collection, options, false);
  }

  // Leaves out whatever is_static claims. The receiving side keeps its
  // own static entities, which is how a periodic sync stays small.
  static std::optional<std::vector<std::uint8_t>>
  encode_dynamic_only(EntityCollection &collection,
                      const Options &options = {}) {
    if (!options.is_static)
      return std::nullopt;
    return encode_mode(collection, options, true);
  }

  // Decodes the whole blob away from the live world first, so a corrupt
  // final entity can't leave half a world behind. After the restore the
  // fixup runs against the live collection, where ids resolve again.
  static DecodeResult decode(EntityCollection &collection,
                             std::span<const std::uint8_t> blob,
                             const Options &options = {}) {
    auto refuse = [](DecodeError error, std::string message) {
      return DecodeResult{error, std::move(message), false, 0};
    };
    if (options.schema_version == 0)
      return refuse(DecodeError::SchemaMismatch,
                    "world_blob: schema_version must be at least 1");
    Reader header{blob};
    auto magic = header.take(4);
    if (!magic || std::string_view(reinterpret_cast<const char *>(magic->data()),
                                   4) != "AHWB")
      return refuse(DecodeError::Corrupt, "world_blob: not a world blob");
    std::uint32_t version = 0, raw_size = 0;
    std::uint8_t flags = 0;
    std::uint64_t hash = 0;
    if (!header(version, flags, raw_size, hash))
      return refuse(DecodeError::Corrupt, "world_blob: truncated header");
    if (version != VERSION)
      return refuse(DecodeError::VersionMismatch,
                    "world_blob: blob is format version " +
                        std::to_string(version) + ", this build reads " +
                        std::to_string(VERSION));
    if (flags & ~std::uint8_t{1})
      return refuse(DecodeError::Corrupt, "world_blob: unknown header flags");
    if (raw_size == 0)
      return refuse(DecodeError::Corrupt, "world_blob: empty payload");
    if (raw_size > options.max_payload_bytes)
      return refuse(DecodeError::TooLarge,
                    "world_blob: payload is " + std::to_string(raw_size) +
                        " bytes, past the cap of " +
                        std::to_string(options.max_payload_bytes));

    const auto rest = blob.subspan(header.pos);
    std::vector<std::uint8_t> payload;
    if (flags & 1) {
      auto inflated = decompress_data(rest);
      if (!inflated || inflated->size() != raw_size)
        return refuse(DecodeError::Corrupt,
                      "world_blob: compressed payload didn't inflate to its "
                      "declared size");
      payload = std::move(*inflated);
    } else {
      if (rest.size() != raw_size)
        return refuse(DecodeError::Corrupt,
                      "world_blob: payload isn't its declared size");
      payload.assign(rest.begin(), rest.end());
    }
    if (core_hash(payload) != hash)
      return refuse(DecodeError::Corrupt,
                    "world_blob: payload hash doesn't match");

    Reader reader{payload};
    std::uint64_t tuple_checksum = 0;
    std::uint32_t schema_version = 0, tag_bits = 0, count = 0;
    std::uint8_t mode = 0;
    if (!reader(tuple_checksum, schema_version, tag_bits, mode, count))
      return refuse(DecodeError::Corrupt, "world_blob: truncated payload");
    if (tuple_checksum != CHECKSUM)
      return refuse(DecodeError::SchemaMismatch,
                    "world_blob: component tuple doesn't match this build. "
                    "A component was added, removed, renamed or reordered, "
                    "and positional payloads can't be read across that.");
    if (schema_version != options.schema_version)
      return refuse(DecodeError::SchemaMismatch,
                    "world_blob: blob is schema version " +
                        std::to_string(schema_version) + ", this build wants " +
                        std::to_string(options.schema_version) +
                        ". Migrating it is the game's envelope, not this "
                        "decoder.");
    if (tag_bits != AFTER_HOURS_MAX_ENTITY_TAGS)
      return refuse(DecodeError::SchemaMismatch,
                    "world_blob: tag width doesn't match this build");
    if (mode > 1)
      return refuse(DecodeError::Corrupt, "world_blob: unknown mode");
    const bool dynamic_only = mode == 1;
    if (dynamic_only && !options.is_static)
      return refuse(DecodeError::MissingStaticPredicate,
                    "world_blob: a dynamic-only blob needs is_static, or "
                    "the decoder can't tell what to preserve");
    constexpr std::size_t MIN_RECORD =
        13 + 8 * ((AFTER_HOURS_MAX_ENTITY_TAGS + 63) / 64) + 8 * MASK_WORDS;
    if (count > reader.remaining() / MIN_RECORD)
      return refuse(DecodeError::Corrupt,
                    "world_blob: entity count can't fit in the payload");

    Entities decoded;
    std::vector<EntityID> permanent;
    std::unordered_set<EntityID> seen;
    decoded.reserve(count);
    for (std::uint32_t i = 0; i < count; i++) {
      std::uint32_t entity_version = 0;
      std::int32_t id = 0, entity_type = 0;
      std::uint8_t entity_flags = 0;
      if (!reader(entity_version, id, entity_type, entity_flags))
        return refuse(DecodeError::Corrupt, "world_blob: truncated entity");
      if (entity_version != VERSION)
        return refuse(DecodeError::VersionMismatch,
                      "world_blob: entity record version doesn't match");
      if (entity_flags & ~std::uint8_t{1})
        return refuse(DecodeError::Corrupt, "world_blob: unknown entity flags");
      // The id indexes the collection's id table, so a wild one is an
      // allocation, not just a number.
      if (id < 0 || id > (1 << 24) || !seen.insert(id).second)
        return refuse(DecodeError::Corrupt,
                      "world_blob: entity id is negative, duplicated or "
                      "absurd");
      auto entity = std::make_shared<Entity>(EntityID{id});
      entity->entity_type = entity_type;
      std::array<std::uint64_t, MASK_WORDS> mask{};
      if (!reader(entity->tags))
        return refuse(DecodeError::Corrupt, "world_blob: truncated tags");
      for (auto &word : mask)
        if (!reader(word))
          return refuse(DecodeError::Corrupt, "world_blob: truncated mask");
      for (std::size_t bit = COUNT; bit < MASK_WORDS * 64; bit++)
        if ((mask[bit / 64] >> (bit % 64)) & 1)
          return refuse(DecodeError::Corrupt,
                        "world_blob: presence mask names a component the "
                        "tuple doesn't have");
      if (!read_components(reader, *entity, mask,
                           std::index_sequence_for<Components...>{}))
        return refuse(DecodeError::Corrupt,
                      "world_blob: component payload didn't decode");
      if (entity_flags & 1)
        permanent.push_back(id);
      decoded.push_back(std::move(entity));
    }
    if (reader.remaining() != 0)
      return refuse(DecodeError::Corrupt,
                    "world_blob: bytes left over after the last entity");

    if (dynamic_only) {
      // Merged and pending alike, without merging: a refusal here has to
      // leave the live world exactly as it found it.
      Entities preserved;
      const Entities *lists[] = {&collection.get_entities(),
                                 &collection.get_temp()};
      for (const Entities *list : lists)
        for (const auto &sp : *list) {
          if (!sp || sp->cleanup || !options.is_static(*sp))
            continue;
          if (!seen.insert(sp->id).second)
            return refuse(DecodeError::Corrupt,
                          "world_blob: a preserved static entity shares an "
                          "id with a decoded one, so these worlds don't "
                          "belong together");
          preserved.push_back(sp);
        }
      for (const auto &sp : preserved) {
        // The restored world belongs to no level load, preserved walls
        // included. Their old stamp would let a dead load destroy them.
        sp->level_scope_id = NO_LEVEL_SCOPE;
        if (collection.is_permanent(sp->id))
          permanent.push_back(sp->id);
        decoded.push_back(sp);
      }
    }
    const std::size_t total = decoded.size();
    if (!collection.restore_entities(std::move(decoded), permanent))
      return refuse(DecodeError::Corrupt,
                    "world_blob: the collection refused the decoded world");
    if (options.fixup)
      options.fixup(collection);
    return DecodeResult{DecodeError::None, {}, dynamic_only, total};
  }

private:
  template <std::size_t... Is>
  static void presence(Entity &entity,
                       std::array<std::uint64_t, MASK_WORDS> &mask,
                       std::index_sequence<Is...>) {
    ((entity.has<Components>() ? mask[Is / 64] |= std::uint64_t{1} << (Is % 64)
                               : 0),
     ...);
  }

  template <std::size_t... Is>
  static bool write_components(Writer &writer, Entity &entity,
                               const std::array<std::uint64_t, MASK_WORDS> &mask,
                               std::index_sequence<Is...>) {
    bool ok = true;
    (((mask[Is / 64] >> (Is % 64)) & 1
          ? ok = ok && detail::serialize_value(writer, entity.get<Components>())
          : ok),
     ...);
    return ok;
  }

  template <std::size_t... Is>
  static bool read_components(Reader &reader, Entity &entity,
                              const std::array<std::uint64_t, MASK_WORDS> &mask,
                              std::index_sequence<Is...>) {
    bool ok = true;
    (((mask[Is / 64] >> (Is % 64)) & 1
          ? ok = ok &&
                 detail::serialize_value(reader, entity.addComponent<Components>())
          : ok),
     ...);
    return ok;
  }

  static std::optional<std::vector<std::uint8_t>>
  encode_mode(EntityCollection &collection, const Options &options,
              bool dynamic_only) {
    if (options.schema_version == 0)
      return std::nullopt;
    collection.merge_entity_arrays();
    std::vector<Entity *> selected;
    for (const auto &sp : collection.get_entities()) {
      if (!sp || sp->cleanup)
        continue;
      if (dynamic_only && options.is_static(*sp))
        continue;
      selected.push_back(sp.get());
    }

    Writer payload;
    std::uint64_t tuple_checksum = CHECKSUM;
    std::uint32_t schema_version = options.schema_version;
    std::uint32_t tag_bits = AFTER_HOURS_MAX_ENTITY_TAGS;
    std::uint8_t mode = dynamic_only ? 1 : 0;
    std::uint32_t count = static_cast<std::uint32_t>(selected.size());
    payload(tuple_checksum, schema_version, tag_bits, mode, count);
    for (Entity *entity : selected) {
      std::uint32_t entity_version = VERSION;
      std::int32_t id = entity->id, entity_type = entity->entity_type;
      std::uint8_t entity_flags = collection.is_permanent(entity->id) ? 1 : 0;
      std::array<std::uint64_t, MASK_WORDS> mask{};
      presence(*entity, mask, std::index_sequence_for<Components...>{});
      bool ok = payload(entity_version, id, entity_type, entity_flags,
                        entity->tags);
      for (auto &word : mask)
        ok = ok && payload(word);
      if (!ok || !write_components(payload, *entity, mask,
                                   std::index_sequence_for<Components...>{}))
        return std::nullopt;
      if (payload.bytes.size() > options.max_payload_bytes)
        return std::nullopt;
    }

    const auto compressed = compress_data(payload.bytes);
    const bool use_compressed = compressed.size() < payload.bytes.size();
    Writer out;
    const std::string_view magic = "AHWB";
    out.raw({reinterpret_cast<const std::uint8_t *>(magic.data()), 4});
    std::uint32_t version = VERSION;
    std::uint8_t flags = use_compressed ? 1 : 0;
    std::uint32_t raw_size = static_cast<std::uint32_t>(payload.bytes.size());
    std::uint64_t hash = core_hash(payload.bytes);
    out(version, flags, raw_size, hash);
    out.raw(use_compressed ? compressed : payload.bytes);
    return out.bytes;
  }
};

} // namespace afterhours::world_blob
