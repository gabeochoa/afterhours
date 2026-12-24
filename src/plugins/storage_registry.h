#pragma once

#include <algorithm>
#include <any>
#include <charconv>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <typeindex>
#include <utility>
#include <vector>

#include "../type_name.h"
#include "snapshot.h"
#include "storage_codec.h"

// Named codecs, and snapshot shapes that reuse them.
//
// A game with a battle export, a save, and a result report usually writes
// three serializers for the same components, and then the three disagree:
// the battle export forgets purchased upgrades, the report loader can't read
// what the game writes. Here a component gets one Codec under one name, in
// whatever payload format that codec likes, and a profile only chooses which
// names a document carries. Adding a component means registering it once and
// naming it in the profiles that want it.
//
// This header is separate from storage_codec.h because profiles need the ECS
// snapshot types and a plain versioned codec doesn't.
namespace afterhours::storage {

enum class Error {
  None,
  InvalidName,
  DuplicateName,
  UnknownName,
  WrongType,
  AlreadyAdded,
  NotInProfile,
  Corrupt,
  TooNew,
};

inline const char *to_string(Error error) {
  switch (error) {
  case Error::None: return "None";
  case Error::InvalidName: return "InvalidName";
  case Error::DuplicateName: return "DuplicateName";
  case Error::UnknownName: return "UnknownName";
  case Error::WrongType: return "WrongType";
  case Error::AlreadyAdded: return "AlreadyAdded";
  case Error::NotInProfile: return "NotInProfile";
  case Error::Corrupt: return "Corrupt";
  case Error::TooNew: return "TooNew";
  }
  return "Corrupt";
}

struct Status {
  Error error = Error::None;
  std::string message;
  [[nodiscard]] bool ok() const { return error == Error::None; }
  [[nodiscard]] explicit operator bool() const { return ok(); }
};

template <typename T> struct Result {
  std::optional<T> value;
  Error error = Error::None;
  std::string message;
  [[nodiscard]] bool ok() const { return error == Error::None; }
  [[nodiscard]] explicit operator bool() const { return ok(); }
};

template <typename T> struct CodecLookup {
  const Codec<T> *codec = nullptr;
  Error error = Error::None;
  std::string message;
  [[nodiscard]] bool ok() const { return codec != nullptr; }
  [[nodiscard]] explicit operator bool() const { return ok(); }
  const Codec<T> *operator->() const { return codec; }
};

// One codec per name, with the type remembered beside it.
//
// Erasing the type into std::any is what lets profiles name components at
// runtime, so the registry stores typeid next to each codec and checks it
// before reaching inside. Asking for the wrong T comes back as
// Error::WrongType naming both types. It can't reinterpret the bytes, and it
// doesn't throw a bad_any_cast from somewhere a caller can't act on.
class CodecRegistry {
public:
  template <typename T>
  Status add(std::string_view name, Codec<T> codec) {
    if (name.empty())
      return {Error::InvalidName, "a codec needs a name"};
    const bool inserted =
        entries
            .emplace(std::string(name),
                     Entry{std::type_index(typeid(T)),
                           std::string(::type_name<T>()), std::move(codec)})
            .second;
    if (!inserted)
      return {Error::DuplicateName,
              "'" + std::string(name) +
                  "' already has a codec; one name means one format, or "
                  "profiles stop agreeing with each other"};
    return {};
  }

  // The pointer stays valid while the registry lives. Entries sit in a map
  // and there's no way to remove one, so registering more can't move it.
  template <typename T>
  [[nodiscard]] CodecLookup<T> get(std::string_view name) const {
    const auto it = entries.find(name);
    if (it == entries.end())
      return {.error = Error::UnknownName,
              .message = "no codec is registered as '" + std::string(name) +
                         "'"};
    if (it->second.type != std::type_index(typeid(T)))
      return {.error = Error::WrongType,
              .message = "'" + std::string(name) + "' holds a codec for " +
                         it->second.registered_type + ", not " +
                         std::string(::type_name<T>())};
    return {.codec = std::any_cast<Codec<T>>(&it->second.codec)};
  }

  [[nodiscard]] bool contains(std::string_view name) const {
    return entries.contains(name);
  }
  [[nodiscard]] std::vector<std::string> names() const {
    std::vector<std::string> out;
    out.reserve(entries.size());
    for (const auto &[name, entry] : entries) {
      (void)entry;
      out.push_back(name);
    }
    return out;
  }

private:
  struct Entry {
    std::type_index type;
    std::string registered_type;
    std::any codec;
  };
  std::map<std::string, Entry, std::less<>> entries;
};

// Which components one document carries. A profile has no converters of its
// own, since forking those is the bug this feature exists to stop.
class SnapshotProfile {
public:
  SnapshotProfile(std::string name, std::vector<std::string> components)
      : profile_name(std::move(name)), component_names(std::move(components)) {
    if (profile_name.empty())
      throw std::invalid_argument("snapshot profile: a profile needs a name");
    std::set<std::string_view> seen;
    for (const std::string &component : component_names) {
      if (component.empty() || !seen.insert(component).second)
        throw std::invalid_argument("snapshot profile '" + profile_name +
                                    "': empty or repeated component '" +
                                    component + "'");
    }
  }

  [[nodiscard]] const std::string &name() const { return profile_name; }
  [[nodiscard]] const std::vector<std::string> &components() const {
    return component_names;
  }
  [[nodiscard]] bool includes(std::string_view component) const {
    return std::find(component_names.begin(), component_names.end(),
                     component) != component_names.end();
  }

private:
  std::string profile_name;
  std::vector<std::string> component_names;
};

// One profile's document: the shape it claimed, plus a canonical snapshot
// whose fields are registered codecs' envelopes.
//
// Each component is one field, "<name>.value", because the converter owns its
// payload. That buys per-component versions and migrations, and it means a
// codec can write JSON, semicolons, or binary without this header caring,
// since canonical tokens are length-prefixed. The cost lands on diffs:
// snapshot::first_difference names the entity and the component that changed,
// and going finer would mean teaching the profile somebody's format.
//
// The document itself rides in a checksummed Codec envelope, so a flipped
// byte anywhere in the structure fails the decode rather than quietly handing
// back a different world. Reading a document doesn't restore entities; it
// hands back typed component values by stable identity, and applying them is
// the game's loading policy.
struct ProfileSnapshot {
  std::string profile;
  std::vector<std::string> components;
  snapshot::CanonicalSnapshot snap;

  [[nodiscard]] bool includes(std::string_view component) const {
    return std::find(components.begin(), components.end(), component) !=
           components.end();
  }

  [[nodiscard]] std::string encode() const;
  [[nodiscard]] static Result<ProfileSnapshot> decode(std::string_view text);

  // Typed values by stable identity, in the snapshot's identity order.
  // Entities that simply don't have the component aren't in the result, while
  // a component the profile never carried is Error::NotInProfile, since
  // those need different answers from a loader. A payload its codec rejects
  // fails the whole extraction: half a component set is worse than none.
  template <typename T>
  [[nodiscard]] Result<std::vector<std::pair<std::string, T>>>
  extract(const CodecRegistry &registry, std::string_view component) const {
    if (!includes(component))
      return {.error = Error::NotInProfile,
              .message = "profile '" + profile + "' doesn't carry '" +
                         std::string(component) + "'"};
    const auto found = registry.get<T>(component);
    if (!found)
      return {.error = found.error, .message = found.message};

    const std::string field = std::string(component) + ".value";
    std::vector<std::pair<std::string, T>> out;
    for (const auto &entity : snap.entities) {
      const snapshot::Field *match = nullptr;
      for (const auto &candidate : entity.fields) {
        if (candidate.first != field)
          continue;
        if (match)
          return {.error = Error::Corrupt,
                  .message = "entity '" + entity.identity + "' has '" +
                             std::string(component) + "' twice"};
        match = &candidate;
      }
      if (!match)
        continue;
      auto decoded = found.codec->decode(match->second);
      if (!decoded.ok())
        return {.error = decoded.status == DecodeStatus::TooNew
                             ? Error::TooNew
                             : Error::Corrupt,
                .message = "entity '" + entity.identity + "' component '" +
                           std::string(component) + "': " +
                           to_string(decoded.status) + " (" + decoded.message +
                           ")"};
      out.emplace_back(entity.identity, std::move(*decoded.value));
    }
    return {.value = std::move(out)};
  }
};

// Fills one profile from code that offers every component it knows about.
//
// The intended shape is one function a game calls with any profile:
//
//   Status offer_all(ProfileWriter &w) {
//     if (auto s = w.add<Health>("health", health_records, identity_of); !s)
//       return s;
//     ...
//   }
//
// Components outside the profile are validated and then skipped. Validating
// first matters: a typo'd name in that shared function errors under every
// profile, rather than hiding until the one profile that wanted it runs.
class ProfileWriter {
public:
  // `base` is canonicalize's output, entities without fields. Fields already
  // on it would ride into every profile unchecked, which is exactly the leak
  // a battle export shouldn't have, so they're refused here.
  ProfileWriter(const CodecRegistry &registry, SnapshotProfile profile,
                snapshot::CanonicalSnapshot base)
      : codecs(&registry), chosen(std::move(profile)), snap(std::move(base)) {
    for (const auto &entity : snap.entities)
      if (!entity.fields.empty())
        throw std::invalid_argument(
            "snapshot profile '" + chosen.name() +
            "': base snapshot already has fields on '" + entity.identity +
            "'");
  }

  [[nodiscard]] const SnapshotProfile &profile() const { return chosen; }

  // IdentityFn: std::string(const EntityHandle &), as in
  // snapshot::add_components, whose unknown-identity error still throws.
  template <typename T, typename IdentityFn>
  Status add(std::string_view component,
             const std::vector<snapshot::ComponentRecord<T>> &records,
             IdentityFn &&identity_of) {
    const auto found = codecs->get<T>(component);
    if (!found)
      return {found.error, found.message};
    if (!chosen.includes(component))
      return {};
    if (added.contains(component))
      return {Error::AlreadyAdded, "'" + std::string(component) +
                                       "' is already in profile '" +
                                       chosen.name() + "'"};
    snapshot::add_components(
        snap, records, identity_of, std::string(component), [&](const T &value) {
          return std::vector<snapshot::Field>{
              {"value", found.codec->encode(value)}};
        });
    added.insert(std::string(component));
    return {};
  }

  // The same offer, taken from the bound collection's live entities. A
  // component outside the profile isn't even traversed, though its name and
  // type are still checked.
  template <typename Component, typename Serializable, typename Converter,
            typename IdentityFn>
  Status take(std::string_view component, Converter &&convert,
              IdentityFn &&identity_of, const snapshot::Options &opt = {}) {
    const auto found = codecs->get<Serializable>(component);
    if (!found)
      return {found.error, found.message};
    if (!chosen.includes(component))
      return {};
    return add<Serializable>(
        component,
        snapshot::take_components<Component, Serializable>(convert, opt),
        identity_of);
  }

  [[nodiscard]] ProfileSnapshot finish() const {
    return {chosen.name(), chosen.components(), snap};
  }

private:
  const CodecRegistry *codecs;
  SnapshotProfile chosen;
  snapshot::CanonicalSnapshot snap;
  std::set<std::string, std::less<>> added;
};

namespace profile_detail {

inline void append_token(std::string &out, std::string_view value) {
  out += std::to_string(value.size());
  out += ':';
  out += value;
}

inline std::optional<std::uint64_t> parse_u64(std::string_view text) {
  if (text.empty())
    return std::nullopt;
  std::uint64_t value = 0;
  const auto r = std::from_chars(text.data(), text.data() + text.size(), value);
  if (r.ec != std::errc{} || r.ptr != text.data() + text.size())
    return std::nullopt;
  return value;
}

inline bool read_token(std::string_view &rest, std::string_view &token) {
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

inline Result<snapshot::CanonicalSnapshot>
corrupt_snapshot(std::string why) {
  return {.error = Error::Corrupt,
          .message = "snapshot profile document: " + std::move(why)};
}

// The reader snapshot::CanonicalSnapshot::encode never had. Tags travel as a
// bitset string, so a document only reads under the tag width it was compiled
// with, which was already true of comparing two encodings.
inline Result<snapshot::CanonicalSnapshot>
decode_canonical(std::string_view text) {
  constexpr std::string_view prefix = "ah-snapshot-v1;";
  if (!text.starts_with(prefix))
    return corrupt_snapshot("not a canonical snapshot");
  std::string_view rest = text.substr(prefix.size());

  snapshot::CanonicalSnapshot out;
  std::set<std::string, std::less<>> identities;
  while (!rest.empty()) {
    std::string_view identity, entity_type, tags, cleanup;
    if (!read_token(rest, identity) || !read_token(rest, entity_type) ||
        !read_token(rest, tags) || !read_token(rest, cleanup))
      return corrupt_snapshot("an entity header doesn't fit");
    if (identity.empty() || !identities.insert(std::string(identity)).second)
      return corrupt_snapshot("empty or repeated identity '" +
                              std::string(identity) + "'");
    int type = 0;
    const auto parsed =
        std::from_chars(entity_type.data(),
                        entity_type.data() + entity_type.size(), type);
    if (parsed.ec != std::errc{} ||
        parsed.ptr != entity_type.data() + entity_type.size())
      return corrupt_snapshot("entity '" + std::string(identity) +
                              "' has a malformed type");
    if (tags.size() != TagBitset{}.size() ||
        tags.find_first_not_of("01") != std::string_view::npos)
      return corrupt_snapshot("entity '" + std::string(identity) +
                              "' has tags from another tag width");
    if (cleanup != "0" && cleanup != "1")
      return corrupt_snapshot("entity '" + std::string(identity) +
                              "' has a malformed cleanup flag");

    const auto semi = rest.find(';');
    if (semi == std::string_view::npos)
      return corrupt_snapshot("entity '" + std::string(identity) +
                              "' has no field count");
    const auto count = parse_u64(rest.substr(0, semi));
    if (!count)
      return corrupt_snapshot("entity '" + std::string(identity) +
                              "' has a malformed field count");
    rest.remove_prefix(semi + 1);

    std::vector<snapshot::Field> fields;
    for (std::uint64_t i = 0; i < *count; ++i) {
      std::string_view name, value;
      if (!read_token(rest, name) || !read_token(rest, value))
        return corrupt_snapshot("a field of '" + std::string(identity) +
                                "' doesn't fit");
      fields.emplace_back(std::string(name), std::string(value));
    }
    std::sort(fields.begin(), fields.end());
    for (std::size_t i = 1; i < fields.size(); ++i)
      if (fields[i - 1].first == fields[i].first)
        return corrupt_snapshot("entity '" + std::string(identity) +
                                "' repeats field '" + fields[i].first + "'");

    out.entities.push_back(
        snapshot::CanonicalEntity{.identity = std::string(identity),
                                  .entity_type = type,
                                  .tags = TagBitset(std::string(tags)),
                                  .cleanup = cleanup == "1",
                                  .fields = std::move(fields)});
  }
  std::sort(out.entities.begin(), out.entities.end(),
            [](const snapshot::CanonicalEntity &a,
               const snapshot::CanonicalEntity &b) {
              return a.identity < b.identity;
            });
  return {.value = std::move(out)};
}

} // namespace profile_detail

inline std::string ProfileSnapshot::encode() const {
  std::string payload;
  profile_detail::append_token(payload, profile);
  profile_detail::append_token(payload, std::to_string(components.size()));
  for (const std::string &component : components)
    profile_detail::append_token(payload, component);
  profile_detail::append_token(payload, snap.encode());
  // The codec's payload version is the document version. Another header
  // inside would just be a second number to keep honest.
  return make_string_codec(1).encode(payload);
}

inline Result<ProfileSnapshot> ProfileSnapshot::decode(std::string_view text) {
  const auto outer = make_string_codec(1).decode(text);
  if (!outer.ok())
    return {.error = outer.status == DecodeStatus::TooNew ? Error::TooNew
                                                           : Error::Corrupt,
            .message = "snapshot profile document: " + outer.message};

  std::string_view rest = *outer.value;
  std::string_view profile, count_text, canonical;
  auto refuse = [](std::string why) -> Result<ProfileSnapshot> {
    return {.error = Error::Corrupt,
            .message = "snapshot profile document: " + std::move(why)};
  };
  if (!profile_detail::read_token(rest, profile) || profile.empty())
    return refuse("no profile name");
  if (!profile_detail::read_token(rest, count_text))
    return refuse("no component count");
  const auto count = profile_detail::parse_u64(count_text);
  if (!count)
    return refuse("malformed component count");

  std::vector<std::string> components;
  std::set<std::string, std::less<>> seen;
  for (std::uint64_t i = 0; i < *count; ++i) {
    std::string_view component;
    if (!profile_detail::read_token(rest, component) || component.empty())
      return refuse("a component name doesn't fit");
    if (!seen.insert(std::string(component)).second)
      return refuse("component '" + std::string(component) + "' repeats");
    components.emplace_back(component);
  }
  if (!profile_detail::read_token(rest, canonical) || !rest.empty())
    return refuse("the snapshot doesn't fit, or bytes remain after it");

  auto snap = profile_detail::decode_canonical(canonical);
  if (!snap)
    return {.error = snap.error, .message = snap.message};

  // A field the profile didn't claim means the document isn't the shape it
  // says it is. Accepting it quietly is how a battle export grows a wallet.
  std::set<std::string> allowed;
  for (const std::string &component : components)
    allowed.insert(component + ".value");
  for (const auto &entity : snap.value->entities)
    for (const auto &field : entity.fields)
      if (!allowed.contains(field.first))
        return refuse("entity '" + entity.identity + "' carries '" +
                      field.first + "', which the profile doesn't claim");

  return {.value = ProfileSnapshot{std::string(profile), std::move(components),
                                   std::move(*snap.value)}};
}

} // namespace afterhours::storage
