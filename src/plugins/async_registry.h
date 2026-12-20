#pragma once

#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace afterhours::async_registry {

struct Status {
  std::string_view name;
  bool busy = false;
  std::string_view phase;
  bool gates_idle = false;
};

inline std::string describe_busy(const std::vector<Status> &statuses) {
  std::string out;
  for (const auto &status : statuses) {
    if (!status.busy || !status.gates_idle) continue;
    if (!out.empty()) out += ", ";
    out += status.phase.empty()
               ? std::string(status.name)
               : std::format("{} ({})", status.name, status.phase);
  }
  return out;
}

// Function pointers over the owner, so the table can be static and no entry
// can dangle when a component is recreated.
template <typename Owner> struct Entry {
  std::string_view name;
  bool (*busy)(const Owner &) = nullptr;
  const char *(*phase)(const Owner &) = nullptr;
  bool gates_idle = false;
};

template <typename Owner> class Registry {
 public:
  explicit Registry(std::vector<Entry<Owner>> entries)
      : held(std::move(entries)) {}

  const std::vector<Entry<Owner>> &entries() const { return held; }

  const Entry<Owner> *find(std::string_view name) const {
    for (const auto &entry : held)
      if (entry.name == name) return &entry;
    return nullptr;
  }

  std::vector<Status> snapshot(const Owner &owner) const {
    std::vector<Status> out;
    out.reserve(held.size());
    for (const auto &entry : held) {
      const char *phase = entry.phase ? entry.phase(owner) : nullptr;
      out.push_back({entry.name, entry.busy && entry.busy(owner),
                     phase ? std::string_view(phase) : std::string_view{},
                     entry.gates_idle});
    }
    return out;
  }

  bool idle(const Owner &owner) const {
    for (const auto &entry : held)
      if (entry.gates_idle && entry.busy && entry.busy(owner)) return false;
    return true;
  }

  std::optional<std::string_view> phase(const Owner &owner,
                                        std::string_view name) const {
    const Entry<Owner> *entry = find(name);
    if (!entry) return std::nullopt;
    const char *phase = entry->phase ? entry->phase(owner) : nullptr;
    return phase ? std::string_view(phase) : std::string_view{};
  }

  std::vector<std::string> problems() const {
    std::vector<std::string> out;
    if (held.empty()) out.push_back("async registry has no entries");
    for (size_t i = 0; i < held.size(); ++i) {
      if (held[i].name.empty())
        out.push_back(std::format("async entry {} has no name", i));
      if (!held[i].busy)
        out.push_back(std::format("'{}' has no busy check", held[i].name));
      for (size_t j = 0; j < i; ++j)
        if (!held[i].name.empty() && held[j].name == held[i].name)
          out.push_back(std::format("duplicate async name '{}'", held[i].name));
    }
    return out;
  }

 private:
  std::vector<Entry<Owner>> held;
};

} // namespace afterhours::async_registry
