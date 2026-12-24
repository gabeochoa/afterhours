#pragma once

#include "config.h"

#if __has_include(<expected>)
#include <expected>
#if defined(__cpp_lib_expected)
namespace ah_std = std;
#else
#include "../expected.hpp"
namespace ah_std = tl; // fallback to tl::expected/unexpected
#endif
#else
#include "../expected.hpp"
namespace ah_std = tl; // fallback to tl::expected/unexpected
#endif
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "logging.h"
#include "type_name.h"

// Opt-in via config.h (AFTER_HOURS_ENABLE_RANDOM): make get_random_match
// actually random (and seedable). Off => no <random>/RandomEngine cost.
#if AFTER_HOURS_RANDOM_ENABLED
#include "random_engine.h"
#endif

// Named assets, loaded once and looked up by name or by an interned handle.
//
// Two ways to read one back, because games want both. get() throws, which is
// right for an asset the game cannot run without. find() returns the failure
// instead, which is right when a missing asset means skipping a sound or
// drawing a placeholder. try_load() is the same choice for loading; load()
// keeps its old void signature and logs what try_load() would have returned.
template <typename T> struct Library {
  enum struct Error {
    DUPLICATE_NAME,
    NO_MATCH,
    MISSING_NAME,
    UNKNOWN_HANDLE,
    CONVERSION_FAILED,
  };

  using Storage = std::map<std::string, T>;
  using iterator = typename Storage::iterator;
  using const_iterator = typename Storage::const_iterator;

  // Dense intern index for this library only; not an EntityHandle (no slot/gen).
  using Handle = uint32_t;
  static constexpr Handle invalid_handle = UINT32_MAX;

  // Error on its own cannot say which asset was missing, and the name is the
  // part a caller puts in a log line or a fallback table. add() and
  // get_random_match() keep returning the bare Error they always have.
  struct Failure {
    Error kind;
    // The missing, duplicated, or unconverted name. Empty only for a handle
    // this library never interned, where there is no name to report.
    std::string name;
    std::string filename; // set by try_load()
    Handle handle = invalid_handle;
    std::string detail; // why conversion failed, when the converter said
  };

  // reference_wrapper rather than T&: std::expected cannot hold a reference
  // until C++26, and this header still has to build as C++20.
  using Found = ah_std::expected<std::reference_wrapper<T>, Failure>;
  using ConstFound =
      ah_std::expected<std::reference_wrapper<const T>, Failure>;

  Storage storage;

 private:
  std::unordered_map<std::string, Handle> handle_by_name;
  std::vector<std::optional<std::string>> name_for_handle;

  // intern() records the name only in handle_by_name, so a handle that was
  // interned but never loaded still has a name worth reporting. Linear, and
  // only on the path that has already failed.
  [[nodiscard]] std::string interned_name(Handle handle) const {
    for (const auto &[name, interned] : handle_by_name)
      if (interned == handle) return name;
    return {};
  }

  [[nodiscard]] Failure missing_handle(Handle handle) const {
    return {Error::UNKNOWN_HANDLE, interned_name(handle), {}, handle, {}};
  }

 public:
  [[nodiscard]] Handle intern(const std::string &name) {
    auto [it, inserted] = handle_by_name.emplace(name, Handle{});
    if (inserted) {
      it->second = static_cast<Handle>(name_for_handle.size());
      name_for_handle.emplace_back(std::nullopt);
    }
    return it->second;
  }

  [[nodiscard]] Handle intern(const char *name) {
    return intern(std::string(name ? name : ""));
  }

  [[nodiscard]] auto size() const { return storage.size(); }
  [[nodiscard]] auto begin() const { return storage.begin(); }
  [[nodiscard]] auto end() const { return storage.end(); }
  [[nodiscard]] auto begin() { return storage.begin(); }
  [[nodiscard]] auto end() { return storage.end(); }
  [[nodiscard]] auto rbegin() const { return storage.rbegin(); }
  [[nodiscard]] auto rend() const { return storage.rend(); }
  [[nodiscard]] auto rbegin() { return storage.rbegin(); }
  [[nodiscard]] auto rend() { return storage.rend(); }
  [[nodiscard]] auto empty() const { return storage.empty(); }

  ah_std::expected<std::string, Error> add(const char *name, const T &item) {
    log_trace("adding {} to the library", name);
    if (storage.find(name) != storage.end()) {
      return ah_std::unexpected(Error::DUPLICATE_NAME);
    }
    storage[name] = item;
    name_for_handle[intern(name)] = name;
    return name;
  }

  [[nodiscard]] T &get(Handle handle) {
    if (!contains(handle)) {
      log_warn("asking for an item by unknown handle {} for {}", handle,
               type_name<T>());
      throw std::out_of_range("Library: unknown handle");
    }
    return storage.at(name_for_handle.at(handle).value());
  }

  [[nodiscard]] const T &get(Handle handle) const {
    if (!contains(handle)) {
      log_warn("asking for an item by unknown handle {} for {}", handle,
               type_name<T>());
      throw std::out_of_range("Library: unknown handle");
    }
    return storage.at(name_for_handle.at(handle).value());
  }

  [[nodiscard]] bool contains(Handle handle) const {
    return handle < name_for_handle.size() &&
           name_for_handle[handle].has_value();
  }

  void reset_handles() {
    name_for_handle.assign(name_for_handle.size(), std::nullopt);
  }

  [[nodiscard]] T &get(const std::string &name) {
    if (!this->contains(name)) {
      log_warn("asking for item: {} but nothing has been loaded with that "
               "name yet {}",
               name.c_str(), type_name<T>());
    }
    return storage.at(name);
  }

  [[nodiscard]] const T &get(const std::string &name) const {
    if (!this->contains(name)) {
      log_warn("asking for item: {} but nothing has been loaded with that "
               "name yet for {}",
               name.c_str(), type_name<T>());
    }
    return storage.at(name);
  }

  [[nodiscard]] bool contains(const std::string &name) const {
    return (storage.find(name) != storage.end());
  }

  // get() without the throw or the warning: the caller decides whether a
  // missing asset is worth a log line. The reference names the stored entry
  // itself, so it stays good until that entry is erased or the library dies.
  [[nodiscard]] Found find(const std::string &name) {
    auto it = storage.find(name);
    if (it == storage.end())
      return ah_std::unexpected(
          Failure{Error::MISSING_NAME, name, {}, invalid_handle, {}});
    return std::ref(it->second);
  }

  [[nodiscard]] ConstFound find(const std::string &name) const {
    auto it = storage.find(name);
    if (it == storage.end())
      return ah_std::unexpected(
          Failure{Error::MISSING_NAME, name, {}, invalid_handle, {}});
    return std::cref(it->second);
  }

  [[nodiscard]] Found find(Handle handle) {
    if (!contains(handle)) return ah_std::unexpected(missing_handle(handle));
    const std::string &name = *name_for_handle[handle];
    auto found = find(name);
    if (!found) found.error().handle = handle;
    return found;
  }

  [[nodiscard]] ConstFound find(Handle handle) const {
    if (!contains(handle)) return ah_std::unexpected(missing_handle(handle));
    const std::string &name = *name_for_handle[handle];
    auto found = find(name);
    if (!found) found.error().handle = handle;
    return found;
  }

  // Loading with the outcome attached, for a caller that has a fallback.
  // Nothing is stored on failure, and a duplicate is still refused before
  // the file is touched, so the converted object cannot leak the way it
  // used to.
  [[nodiscard]] Found try_load(const char *filename, const char *name) {
    log_trace("Loading {}: {} from {}", type_name<T>(), name, filename);
    if (contains(name)) {
      log_warn("{} '{}' is already loaded, skipping {}", type_name<T>(), name,
               filename);
      return ah_std::unexpected(
          Failure{Error::DUPLICATE_NAME, name, filename, intern(name), {}});
    }
    auto converted = try_convert_filename_to_object(name, filename);
    if (!converted) {
      log_error("{} '{}' did not load from {}: {}", type_name<T>(), name,
                filename, converted.error());
      return ah_std::unexpected(Failure{Error::CONVERSION_FAILED, name,
                                        filename, invalid_handle,
                                        converted.error()});
    }
    if (!this->add(name, *converted)) {
      // Only a converter that loaded this same name on its way through gets
      // here. The stored entry won, so this copy is ours to free.
      unload(*converted);
      return ah_std::unexpected(
          Failure{Error::DUPLICATE_NAME, name, filename, intern(name), {}});
    }
    return find(std::string(name));
  }

  virtual void load(const char *filename, const char *name) {
    (void)try_load(filename, name);
  }

  virtual T convert_filename_to_object(const char *name,
                                       const char *filename) = 0;

  // The conversion hook that can say no. Returning T was never enough for
  // the backends here, because a failed raylib load hands back an empty
  // object rather than failing, and only the subclass knows how to tell.
  // Override this when the subclass can tell; the default keeps every
  // existing convert_filename_to_object() working, including one that
  // throws, which now becomes CONVERSION_FAILED instead of travelling up
  // through load().
  virtual ah_std::expected<T, std::string>
  try_convert_filename_to_object(const char *name, const char *filename) {
#if defined(__cpp_exceptions)
    try {
      return convert_filename_to_object(name, filename);
    } catch (const std::exception &e) {
      return ah_std::unexpected(std::string(e.what()));
    } catch (...) {
      return ah_std::unexpected(
          std::string("conversion threw something that is not an exception"));
    }
#else
    return convert_filename_to_object(name, filename);
#endif
  }

  void unload_all() {
    log_info("Library<{}> loaded {} items", type_name<T>(), storage.size());
    for (auto kv : storage) {
      unload(kv.second);
    }
    reset_handles();
  }
  virtual void unload(T) = 0;

  [[nodiscard]] ah_std::expected<T, Error>
  get_random_match(const std::string &key) const {
    auto matches = lookup(key);
    size_t num_matches =
        static_cast<size_t>(std::distance(matches.first, matches.second));
    if (num_matches == 0) {
      return ah_std::unexpected(Error::NO_MATCH);
    }

    size_t idx = 0;
#if AFTER_HOURS_RANDOM_ENABLED
    if (num_matches > 1) {
      idx = static_cast<size_t>(afterhours::RandomEngine::get().get_int(
          0, static_cast<int>(num_matches) - 1));
    }
#endif
    const_iterator start(matches.first);
    std::advance(start, idx);
    return start->second;
  }

  [[nodiscard]] auto lookup(const std::string &key) const
      -> std::pair<const_iterator, const_iterator> {
    auto p = storage.lower_bound(key);
    auto q = storage.end();
    if (p != q && p->first == key) {
      return std::make_pair(p, std::next(p));
    } else {
      auto r = p;
      while (r != q && r->first.compare(0, key.size(), key) == 0) {
        ++r;
      }
      return std::make_pair(p, r);
    }
  }
};
