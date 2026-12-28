#pragma once

// A settings file that tolerates new fields.
//
// settings_table already applies a field table to JSON; what it does not own
// is the file's life: a version, migrations between versions, a corrupt
// file not half-applying, a newer build's keys surviving an older build's
// save, comments surviving both. Pharmasea's version is a positional binary
// archive with "we dont want to add a new field and break all past save
// games" written on it.
//
//   settings_store::Store<Data> store(3, fields);
//   store.migration(1, [](json &j) { j["vsync"] = true; return true; });
//   store.migration(2, [](json &j) { j["master"] = j["volume"]; return true; });
//   auto r = store.load(path, data);   // Missing | Ok | Migrated | Corrupt | TooNew
//   store.save(path, data);            // atomic, comments and unknown keys kept
//
// Adding a field is not a migration: absent fields keep the defaults the
// caller loaded into, so bump the version only when a field's meaning
// changes. No "_version" in the file reads as version 1, which is what
// every file written before this existed is.

#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "input_binding_codec.h"
#include "input_remap.h"
#include "settings_table.h"

namespace afterhours::settings_store {

enum class Status { Missing, Ok, Migrated, Corrupt, TooNew };

struct Result {
  Status status = Status::Corrupt;
  int found_version = 0;
  std::string message;
  [[nodiscard]] bool usable() const {
    return status == Status::Missing || status == Status::Ok ||
           status == Status::Migrated;
  }
};

template <typename T> class Store {
 public:
  using MigrationFn = std::function<bool(json &)>;

  Store(int version, std::vector<SettingField<T>> fields)
      : schema_version(version), setting_fields(std::move(fields)) {}

  Store &migration(int from_version, MigrationFn fn) {
    migrations[from_version] = std::move(fn);
    return *this;
  }
  [[nodiscard]] int version() const { return schema_version; }
  // The whole document, unknown keys and bindings included.
  json &document() { return stored_document; }
  [[nodiscard]] const json &document() const { return stored_document; }

  Result load(const std::filesystem::path &path, T &data) {
    std::ifstream in(path);
    if (!in) {
      stored_document = json::object();
      raw_text.clear();
      return {Status::Missing, 0, "no settings file; defaults stand"};
    }
    std::string raw((std::istreambuf_iterator<char>(in)),
                    std::istreambuf_iterator<char>());
    json doc;
    try {
      doc = settings_preserve::parse_tolerant(raw);
    } catch (const std::exception &e) {
      return {Status::Corrupt, 0, e.what()};
    }
    if (!doc.is_object())
      return {Status::Corrupt, 0, "settings root is not an object"};
    int found = 1;
    if (doc.contains("_version")) {
      if (!doc.at("_version").is_number_integer())
        return {Status::Corrupt, 0, "_version is not an integer"};
      found = doc.at("_version").template get<int>();
    }
    if (found > schema_version)
      return {Status::TooNew, found,
              "settings are from a newer build; left untouched"};
    if (found < 1)
      return {Status::Corrupt, found, "_version must be at least 1"};
    for (int v = found; v < schema_version; ++v) {
      const auto it = migrations.find(v);
      if (it == migrations.end() || !it->second)
        return {Status::Corrupt, found,
                "no migration from version " + std::to_string(v)};
      if (!it->second(doc))
        return {Status::Corrupt, found,
                "migration from version " + std::to_string(v) + " failed"};
    }
    // Apply to a copy: a type error mid-table must not half-load a screen.
    T candidate = data;
    std::string error;
    if (!settings_from_json(candidate, setting_fields, doc, &error))
      return {Status::Corrupt, found, error};
    data = std::move(candidate);
    stored_document = doc;
    raw_text = std::move(raw);
    return {found == schema_version ? Status::Ok : Status::Migrated, found, {}};
  }

  bool save(const std::filesystem::path &path, const T &data) {
    if (!stored_document.is_object())
      stored_document = json::object();
    stored_document.update(settings_to_json(data, setting_fields));
    stored_document["_version"] = schema_version;
    std::string content = stored_document.dump(2);
    if (!raw_text.empty()) {
      // Comments and formatting elsewhere in the file are the player's.
      if (const std::string spliced =
              settings_preserve::splice(raw_text, stored_document);
          !spliced.empty())
        content = spliced;
    }
    if (!files::write_string_atomic(path, content))
      return false;
    raw_text = content;
    return true;
  }

 private:
  int schema_version;
  std::vector<SettingField<T>> setting_fields;
  std::map<int, MigrationFn> migrations;
  json stored_document = json::object();
  std::string raw_text;
};

// Bindings in the same document, keyed by action NAME: reordering an action
// enum must not remap a player's keys. Values are input_binding_codec
// strings, so a gamepad button survives as "FaceDown", not 7.
inline json bindings_to_json(const key_remap::Mapping &mapping,
                             const std::map<int, std::string> &names) {
  json out = json::object();
  for (const auto &[action, bindings] : mapping) {
    const auto name = names.find(action);
    if (name == names.end())
      continue;
    json list = json::array();
    for (const auto &binding : bindings)
      list.push_back(json(input_binding_codec::encode(binding)));
    out[name->second] = list;
  }
  return out;
}

// Unknown action names are ignored (a newer build's action), a malformed
// binding refuses the whole document and leaves the mapping untouched.
// Actions absent from the file keep their defaults.
inline bool bindings_from_json(const json &doc, key_remap::Mapping &mapping,
                               const std::map<int, std::string> &names) {
  if (!doc.is_object())
    return false;
  key_remap::Mapping candidate = mapping;
  for (const auto &[action, name] : names) {
    if (!doc.contains(name))
      continue;
    const json list = doc.at(name);
    if (!list.is_array())
      return false;
    std::vector<std::string> records;
    for (const json &entry : list.array_values()) {
      if (!entry.is_string())
        return false;
      records.push_back(entry.template get<std::string>());
    }
    auto decoded = input_binding_codec::decode_bindings(records);
    if (!decoded)
      return false;
    candidate[action] = std::move(*decoded);
  }
  mapping = std::move(candidate);
  return true;
}

} // namespace afterhours::settings_store
