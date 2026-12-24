#pragma once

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
      : version_(version), fields_(std::move(fields)) {}

  Store &migration(int from_version, MigrationFn fn) {
    migrations_[from_version] = std::move(fn);
    return *this;
  }
  [[nodiscard]] int version() const { return version_; }
  json &document() { return document_; }
  [[nodiscard]] const json &document() const { return document_; }

  Result load(const std::filesystem::path &path, T &data) {
    std::ifstream in(path);
    if (!in) {
      document_ = json::object();
      raw_.clear();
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
    if (found > version_)
      return {Status::TooNew, found,
              "settings are from a newer build; left untouched"};
    if (found < 1)
      return {Status::Corrupt, found, "_version must be at least 1"};
    for (int v = found; v < version_; ++v) {
      const auto it = migrations_.find(v);
      if (it == migrations_.end() || !it->second)
        return {Status::Corrupt, found,
                "no migration from version " + std::to_string(v)};
      if (!it->second(doc))
        return {Status::Corrupt, found,
                "migration from version " + std::to_string(v) + " failed"};
    }
    T candidate = data;
    std::string error;
    if (!settings_from_json(candidate, fields_, doc, &error))
      return {Status::Corrupt, found, error};
    data = std::move(candidate);
    document_ = doc;
    raw_ = std::move(raw);
    return {found == version_ ? Status::Ok : Status::Migrated, found, {}};
  }

  bool save(const std::filesystem::path &path, const T &data) {
    if (!document_.is_object())
      document_ = json::object();
    document_.update(settings_to_json(data, fields_));
    document_["_version"] = version_;
    std::string content = document_.dump(2);
    if (!raw_.empty()) {
      if (const std::string spliced =
              settings_preserve::splice(raw_, document_);
          !spliced.empty())
        content = spliced;
    }
    if (!files::write_string_atomic(path, content))
      return false;
    raw_ = content;
    return true;
  }

 private:
  int version_;
  std::vector<SettingField<T>> fields_;
  std::map<int, MigrationFn> migrations_;
  json document_ = json::object();
  std::string raw_;
};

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
