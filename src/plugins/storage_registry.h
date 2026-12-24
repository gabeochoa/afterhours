#pragma once

#include <algorithm>
#include <any>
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

// Named codecs, plus profiles choosing which names a document carries.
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

// Checks typeid first, so the wrong T is WrongType, never reinterpreted.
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

  // Valid while the registry lives; map entries never move or leave.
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
    for (const auto &entry : entries)
      out.push_back(entry.first);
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
    return std::ranges::find(component_names, component) !=
           component_names.end();
  }

private:
  std::string profile_name;
  std::vector<std::string> component_names;
};

// One "<name>.value" codec envelope per component; no entities restored.
struct ProfileSnapshot {
  std::string profile;
  std::vector<std::string> components;
  snapshot::CanonicalSnapshot snap;

  [[nodiscard]] bool includes(std::string_view component) const {
    return std::ranges::find(components, component) != components.end();
  }

  [[nodiscard]] std::string encode() const;
  [[nodiscard]] static Result<ProfileSnapshot> decode(std::string_view text);

  // A payload its codec rejects fails the whole extraction, not half of it.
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

// Validates before skipping out-of-profile components, so typos always fail.
class ProfileWriter {
public:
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

  // IdentityFn: std::string(const EntityHandle &); unknown identities throw.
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

inline bool read_token(std::string_view &rest, std::string_view &token) {
  const auto colon = rest.find(':');
  if (colon == std::string_view::npos)
    return false;
  const auto length = detail::parse_number<std::uint64_t>(rest.substr(0, colon));
  if (!length || *length > rest.size() - colon - 1)
    return false;
  token = rest.substr(colon + 1, static_cast<std::size_t>(*length));
  rest.remove_prefix(colon + 1 + static_cast<std::size_t>(*length));
  return true;
}

template <typename T> Result<T> corrupt(std::string why) {
  return {.error = Error::Corrupt,
          .message = "snapshot profile document: " + std::move(why)};
}

// Tags are bitset strings, so reads need the tag width they were built with.
inline Result<snapshot::CanonicalSnapshot>
decode_canonical(std::string_view text) {
  const auto bad = &corrupt<snapshot::CanonicalSnapshot>;
  constexpr std::string_view prefix = "ah-snapshot-v1;";
  if (!text.starts_with(prefix))
    return bad("not a canonical snapshot");
  std::string_view rest = text.substr(prefix.size());

  snapshot::CanonicalSnapshot out;
  std::set<std::string, std::less<>> identities;
  while (!rest.empty()) {
    std::string_view identity, entity_type, tags, cleanup;
    if (!read_token(rest, identity) || !read_token(rest, entity_type) ||
        !read_token(rest, tags) || !read_token(rest, cleanup))
      return bad("an entity header doesn't fit");
    if (identity.empty() || !identities.insert(std::string(identity)).second)
      return bad("empty or repeated identity '" +
                              std::string(identity) + "'");
    const auto type = detail::parse_number<int>(entity_type);
    if (!type)
      return bad(
          "entity '" + std::string(identity) + "' has a malformed type");
    if (tags.size() != TagBitset{}.size() ||
        tags.find_first_not_of("01") != std::string_view::npos)
      return bad("entity '" + std::string(identity) +
                              "' has tags from another tag width");
    if (cleanup != "0" && cleanup != "1")
      return bad("entity '" + std::string(identity) +
                              "' has a malformed cleanup flag");

    const auto semi = rest.find(';');
    if (semi == std::string_view::npos)
      return bad("entity '" + std::string(identity) +
                              "' has no field count");
    const auto count = detail::parse_number<std::uint64_t>(rest.substr(0, semi));
    if (!count)
      return bad("entity '" + std::string(identity) +
                              "' has a malformed field count");
    rest.remove_prefix(semi + 1);

    std::vector<snapshot::Field> fields;
    for (std::uint64_t i = 0; i < *count; ++i) {
      std::string_view name, value;
      if (!read_token(rest, name) || !read_token(rest, value))
        return bad("a field of '" + std::string(identity) +
                                "' doesn't fit");
      fields.emplace_back(std::string(name), std::string(value));
    }
    std::sort(fields.begin(), fields.end());
    for (std::size_t i = 1; i < fields.size(); ++i)
      if (fields[i - 1].first == fields[i].first)
        return bad("entity '" + std::string(identity) +
                                "' repeats field '" + fields[i].first + "'");

    out.entities.push_back(
        snapshot::CanonicalEntity{.identity = std::string(identity),
                                  .entity_type = *type,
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
  snapshot::detail::append_token(payload, profile);
  snapshot::detail::append_token(payload, std::to_string(components.size()));
  for (const std::string &component : components)
    snapshot::detail::append_token(payload, component);
  snapshot::detail::append_token(payload, snap.encode());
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
  const auto refuse = &profile_detail::corrupt<ProfileSnapshot>;
  if (!profile_detail::read_token(rest, profile) || profile.empty())
    return refuse("no profile name");
  if (!profile_detail::read_token(rest, count_text))
    return refuse("no component count");
  const auto count = detail::parse_number<std::uint64_t>(count_text);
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
