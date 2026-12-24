#pragma once

#include <cstddef>
#include <exception>
#include <format>
#include <functional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "../core/entity_collection.h"
#include "../core/entity_handle.h"
#include "../logging.h"

// Default Json targets compile vendor/yyjson/yyjson.c as C.
// AFTERHOURS_LEVEL_JSON_TYPE substitute needs surface below and std::exception field errors.
#ifndef AFTERHOURS_LEVEL_JSON_TYPE
#define AFTERHOURS_LEVEL_BUILTIN_JSON
#include "json.h"
#endif

namespace afterhours::level {

#ifdef AFTERHOURS_LEVEL_BUILTIN_JSON
using Json = ::afterhours::Json;
#else
using Json = AFTERHOURS_LEVEL_JSON_TYPE;
#endif

enum class ErrorKind {
  UnknownType,
  MalformedRecord,
  InvalidField,
  NoWriter,
  StaleEntity,
  TypeMismatch,
  ConstructFailed,
  WriteFailed,
};

struct Error {
  ErrorKind kind = ErrorKind::UnknownType;
  std::string type;
  std::size_t index = 0;
  std::string message;
};

// Generation handles only: recycled slots must not alias newcomers.
struct LoadedLevel {
  struct Entry {
    EntityHandle handle = EntityHandle::invalid();
    std::string type;
  };

  std::vector<Entry> entries;

  [[nodiscard]] std::size_t size() const { return entries.size(); }

  [[nodiscard]] bool empty() const { return entries.empty(); }
};

struct LoadResult {
  LoadedLevel level;
  std::vector<Error> errors;

  [[nodiscard]] bool ok() const { return errors.empty(); }
};

struct WriteResult {
  Json records = Json::array();
  std::vector<Error> errors;

  [[nodiscard]] bool ok() const { return errors.empty(); }
};

class Registry {
public:
  using Construct = std::function<void(Entity &, const Json &)>;
  // Registry owns type; guard component reads, missing get<T>() is unrecoverable.
  using Write = std::function<void(const Entity &, Json &)>;

  bool register_type(std::string name, Construct construct, Write write) {
    if (name.empty() || !construct) return false;
    if (types.contains(name)) return false;
    types.emplace(std::move(name), Type{std::move(construct), std::move(write)});
    return true;
  }

  [[nodiscard]] bool has(const std::string &name) const { return types.contains(name); }

  [[nodiscard]] std::size_t size() const { return types.size(); }

  void clear() { types.clear(); }

  // Bad records skipped; half-built failures stay visible until sweep.
  [[nodiscard]] LoadResult load(EntityCollection &collection, const Json &records) const {
    LoadResult out;
    if (!records.is_array()) {
      fail(out.errors, ErrorKind::MalformedRecord, "", 0,
           std::format("level records must be a JSON array, got {}", records.type_name()));
      return out;
    }
    out.level.entries.reserve(records.size());
    for (std::size_t i = 0; i < records.size(); ++i) {
      const Json rec = records[i];
      if (!rec.is_object()) {
        fail(out.errors, ErrorKind::MalformedRecord, "", i,
             std::format("level record {} must be a JSON object, got {}", i, rec.type_name()));
        continue;
      }
      if (!rec.contains("type") || !rec.at("type").is_string()) {
        fail(out.errors, ErrorKind::MalformedRecord, "", i,
             std::format("level record {} has no string \"type\" field", i));
        continue;
      }
      const std::string type = rec.at("type").template get<std::string>();
      const auto it = types.find(type);
      if (it == types.end()) {
        fail(out.errors, ErrorKind::UnknownType, type, i,
             std::format("unregistered level entity type: {}", type));
        continue;
      }
      Entity &entity = collection.createEntity();
      try {
        it->second.construct(entity, rec);
      } catch (const std::exception &e) {
        collection.markIDForCleanup(entity.id);
        fail(out.errors, callback_kind(e, ErrorKind::ConstructFailed), type, i,
             std::format("level record {} ({}): {}", i, type, e.what()));
        continue;
      } catch (...) {
        collection.markIDForCleanup(entity.id);
        fail(out.errors, ErrorKind::ConstructFailed, type, i,
             std::format("level record {} ({}): construct threw a non-std::exception", i, type));
        continue;
      }
      const EntityHandle handle = collection.handle_for(entity);
      if (!handle.valid()) {
        collection.markIDForCleanup(entity.id);
        fail(out.errors, ErrorKind::ConstructFailed, type, i,
             std::format("level record {} ({}): could not take a handle for the new entity", i, type));
        continue;
      }
      out.level.entries.push_back({handle, type});
    }
    return out;
  }

  // Stale errors, cleanup-marked omitted silently, spoofed type rejected.
  [[nodiscard]] WriteResult write_back(const EntityCollection &collection,
                                       const LoadedLevel &loaded) const {
    WriteResult out;
    for (std::size_t i = 0; i < loaded.entries.size(); ++i) {
      const auto &entry = loaded.entries[i];
      const OptEntity resolved = collection.resolve(entry.handle);
      if (!resolved) {
        fail(out.errors, ErrorKind::StaleEntity, entry.type, i,
             std::format("level entity {} ({}) is gone (stale handle)", i, entry.type));
        continue;
      }
      const Entity &entity = resolved.asE();
      if (entity.cleanup) continue;
      const auto it = types.find(entry.type);
      if (it == types.end()) {
        fail(out.errors, ErrorKind::UnknownType, entry.type, i,
             std::format("unregistered level entity type: {}", entry.type));
        continue;
      }
      if (!it->second.write) {
        fail(out.errors, ErrorKind::NoWriter, entry.type, i,
             std::format("no write-back for level entity type: {}", entry.type));
        continue;
      }
      Json rec = Json::object();
      try {
        it->second.write(entity, rec);
        if (!rec.is_object()) {
          fail(out.errors, ErrorKind::WriteFailed, entry.type, i,
               std::format("level entity {} ({}) write produced a {}, not an object",
                            i, entry.type, rec.type_name()));
          continue;
        }
        if (rec.contains("type")) {
          const Json written = rec.at("type");
          if (!written.is_string() || written.template get<std::string>() != entry.type) {
            fail(out.errors, ErrorKind::TypeMismatch, entry.type, i,
                 std::format("level entity {} ({}) write set \"type\" to {}, refusing to spoof it",
                              i, entry.type,
                              written.is_string() ? written.template get<std::string>()
                                                  : written.type_name()));
            continue;
          }
        }
      } catch (const std::exception &e) {
        fail(out.errors, callback_kind(e, ErrorKind::WriteFailed), entry.type, i,
             std::format("level entity {} ({}): {}", i, entry.type, e.what()));
        continue;
      } catch (...) {
        fail(out.errors, ErrorKind::WriteFailed, entry.type, i,
             std::format("level entity {} ({}) write threw a non-std::exception", i, entry.type));
        continue;
      }
      try {
        rec["type"] = entry.type;
        out.records.push_back(std::move(rec));
      } catch (const std::exception &e) {
        fail(out.errors, callback_kind(e, ErrorKind::WriteFailed), entry.type, i,
             std::format("level entity {} ({}): {}", i, entry.type, e.what()));
      } catch (...) {
        fail(out.errors, ErrorKind::WriteFailed, entry.type, i,
             std::format("level entity {} ({}) write threw a non-std::exception", i, entry.type));
      }
    }
    return out;
  }

  // Stale skipped: recycled newcomer never marked.
  static void unload(EntityCollection &collection, LoadedLevel &loaded) {
    for (auto &entry : loaded.entries) {
      if (const OptEntity resolved = collection.resolve(entry.handle))
        collection.markIDForCleanup(resolved.asE().id);
    }
    loaded.entries.clear();
  }

private:
  struct Type {
    Construct construct;
    Write write;
  };

  static ErrorKind callback_kind(const std::exception &e, ErrorKind fallback) {
#ifdef AFTERHOURS_LEVEL_BUILTIN_JSON
    if (dynamic_cast<const JsonError *>(&e)) return ErrorKind::InvalidField;
#else
    (void)e;
#endif
    return fallback;
  }

  static void fail(std::vector<Error> &errors, ErrorKind kind, std::string type,
                   std::size_t index, std::string message) {
    errors.push_back({kind, std::move(type), index, std::move(message)});
    log_error("level: {}", errors.back().message);
  }

  std::unordered_map<std::string, Type> types;
};

}
