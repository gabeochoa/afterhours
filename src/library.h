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

// get() throws; find() and try_load() return the Failure instead.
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

  // name is empty only for a handle this library never interned.
  struct Failure {
    Error kind;
    std::string name;
    std::string filename; // try_load() only
    Handle handle = invalid_handle;
    std::string detail; // the converter's words, when it had any
  };

  // expected can't hold a reference until C++26.
  using Found = ah_std::expected<std::reference_wrapper<T>, Failure>;
  using ConstFound =
      ah_std::expected<std::reference_wrapper<const T>, Failure>;

  Storage storage;

 private:
  std::unordered_map<std::string, Handle> handle_by_name;
  std::vector<std::optional<std::string>> name_for_handle;

  // Linear, but only after a failure; intern() records the name nowhere else.
  [[nodiscard]] Failure missing_handle(Handle handle) const {
    for (const auto &[name, interned] : handle_by_name)
      if (interned == handle)
        return {Error::UNKNOWN_HANDLE, name, {}, handle};
    return {Error::UNKNOWN_HANDLE, {}, {}, handle};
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

  // The reference stays good until the entry is erased or the library dies.
  [[nodiscard]] Found find(const std::string &name) {
    auto it = storage.find(name);
    if (it == storage.end())
      return ah_std::unexpected(Failure{Error::MISSING_NAME, name});
    return std::ref(it->second);
  }

  [[nodiscard]] ConstFound find(const std::string &name) const {
    auto it = storage.find(name);
    if (it == storage.end())
      return ah_std::unexpected(Failure{Error::MISSING_NAME, name});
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

  // Nothing is stored on failure; duplicates are refused before conversion.
  [[nodiscard]] Found try_load(const char *filename, const char *name) {
    log_trace("Loading {}: {} from {}", type_name<T>(), name, filename);
    const auto duplicate = [&] {
      return ah_std::unexpected(
          Failure{Error::DUPLICATE_NAME, name, filename, intern(name)});
    };
    if (contains(name)) {
      log_warn("{} '{}' is already loaded, skipping {}", type_name<T>(), name,
               filename);
      return duplicate();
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
      unload(*converted); // the converter stored this name itself
      return duplicate();
    }
    return find(std::string(name));
  }

  virtual void load(const char *filename, const char *name) {
    (void)try_load(filename, name);
  }

  virtual T convert_filename_to_object(const char *name,
                                       const char *filename) = 0;

  // Override when only the subclass can tell an empty object from a real one.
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
