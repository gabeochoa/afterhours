#pragma once

#include <algorithm>
#include <cctype>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "../../ecs.h"
#include "../../logging.h"

namespace afterhours {
namespace gallery {

struct Screen {
  std::string name;
  std::string category;
  std::string description;
  std::function<std::unique_ptr<SystemBase>()> create;
};

// Screens registered by name, plus the category policy a host owns: the
// order its categories list in, and any legacy labels that fold into them.
// Categories outside the order follow in the order they first appear.
struct Gallery {
  std::vector<std::string> category_order;
  std::map<std::string, std::string> category_aliases;
  std::string uncategorised = "Uncategorised";
  // Runs before a screen is created, for per-screen fonts and the like.
  std::function<void(std::string_view)> on_create;

  bool add(Screen screen) {
    if (screen.name.empty() || !screen.create) {
      log_error("gallery: a screen needs a name and a factory");
      return false;
    }
    if (screens.contains(screen.name)) {
      log_error("gallery: '{}' is already registered", screen.name);
      return false;
    }
    screens.emplace(screen.name, std::move(screen));
    return true;
  }

  template <typename SystemType>
  bool add(std::string name, std::string category, std::string description) {
    return add({std::move(name), std::move(category),
                std::move(description),
                [] { return std::make_unique<SystemType>(); }});
  }

  [[nodiscard]] bool has(std::string_view name) const {
    return screens.contains(std::string(name));
  }
  [[nodiscard]] const Screen *find(std::string_view name) const {
    const auto it = screens.find(std::string(name));
    return it == screens.end() ? nullptr : &it->second;
  }
  [[nodiscard]] std::size_t size() const { return screens.size(); }

  // Sorted by name, so listings and navigation don't depend on link order.
  [[nodiscard]] std::vector<std::string> names() const {
    std::vector<std::string> out;
    for (const auto &[name, screen] : screens)
      out.push_back(name);
    return out;
  }

  [[nodiscard]] std::string category_of(std::string_view category) const {
    if (category.empty())
      return uncategorised;
    const auto it = category_aliases.find(std::string(category));
    return it == category_aliases.end() ? std::string(category) : it->second;
  }

  std::unique_ptr<SystemBase> create(std::string_view name) const {
    const Screen *screen = find(name);
    if (!screen)
      return nullptr;
    if (on_create)
      on_create(name);
    return screen->create();
  }

  [[nodiscard]] std::string listing() const {
    std::string out = "Available screens:\n";
    std::optional<std::string> shown;
    for (const Screen *screen : grouped()) {
      const std::string category = category_of(screen->category);
      if (shown != category) {
        out += std::format("\n  {}:\n", category);
        shown = category;
      }
      out += std::format("    --screen={:<22}{}\n", screen->name,
                         screen->description);
    }
    return out;
  }

  // Every screen, grouped under the host's category order.
  [[nodiscard]] std::vector<const Screen *> grouped() const {
    std::vector<std::string> categories = category_order;
    for (const auto &[name, screen] : screens) {
      const std::string category = category_of(screen.category);
      if (std::find(categories.begin(), categories.end(), category) ==
          categories.end())
        categories.push_back(category);
    }
    std::vector<const Screen *> out;
    for (const std::string &category : categories)
      for (const auto &[name, screen] : screens)
        if (category_of(screen.category) == category)
          out.push_back(&screen);
    return out;
  }

private:
  std::map<std::string, Screen> screens;
};

// The registry the registration macro writes to. Apps with several
// galleries, and tests, use their own Gallery instead.
inline Gallery &default_gallery() {
  static Gallery instance;
  return instance;
}

// The pure model behind the navigator: categories that expand, a search
// that overrides expansion, and a cursor that stays in range.
struct ScreenTree {
  struct Entry {
    std::string name;
    std::string category;
    std::string description;
    int screen_index = -1;
  };
  struct Row {
    std::string label;
    int entry = -1;
    [[nodiscard]] bool header() const { return entry < 0; }
  };

  std::vector<Entry> entries;
  std::vector<Row> rows;
  std::set<std::string> expanded;
  std::string query;
  int cursor = 0;

  static std::string lower(std::string_view value) {
    std::string out(value);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
      return static_cast<char>(std::tolower(c));
    });
    return out;
  }

  void rebuild() {
    const std::string needle = lower(query);
    rows.clear();
    std::set<std::string> seen;
    std::string group;
    bool first = true;
    // Entries arrive grouped, so a category change is the header.
    for (std::size_t i = 0; i < entries.size(); ++i) {
      const Entry &entry = entries[i];
      if (!seen.insert(entry.name).second)
        continue;
      if (!needle.empty() &&
          lower(std::format("{} {} {}", entry.name, entry.category,
                            entry.description))
                  .find(needle) == std::string::npos)
        continue;
      if (first || entry.category != group) {
        group = entry.category;
        first = false;
        rows.push_back({group, -1});
      }
      if (needle.empty() && !expanded.contains(group))
        continue;
      rows.push_back({entry.name, static_cast<int>(i)});
    }
    cursor = std::clamp(cursor, 0,
                        std::max(0, static_cast<int>(rows.size()) - 1));
  }

  void move(int amount) {
    cursor = std::clamp(cursor + amount, 0,
                        std::max(0, static_cast<int>(rows.size()) - 1));
  }

  void toggle(int row) {
    if (row < 0 || row >= static_cast<int>(rows.size()) ||
        !rows[row].header())
      return;
    const std::string label = rows[row].label;
    if (!expanded.erase(label))
      expanded.insert(label);
    rebuild();
    for (std::size_t i = 0; i < rows.size(); ++i)
      if (rows[i].header() && rows[i].label == label) {
        cursor = static_cast<int>(i);
        return;
      }
  }

  void left() {
    if (rows.empty())
      return;
    if (rows[cursor].header()) {
      if (expanded.contains(rows[cursor].label))
        toggle(cursor);
      return;
    }
    while (cursor > 0 && !rows[cursor].header())
      --cursor;
  }

  void right() {
    if (rows.empty() || !rows[cursor].header())
      return;
    if (!expanded.contains(rows[cursor].label)) {
      toggle(cursor);
      return;
    }
    move(1);
  }

  // Opens the screen's category and puts the cursor on the screen itself.
  void reveal(int screen_index) {
    query.clear();
    for (const Entry &entry : entries)
      if (entry.screen_index == screen_index)
        expanded.insert(entry.category);
    rebuild();
    for (std::size_t i = 0; i < rows.size(); ++i)
      if (!rows[i].header() &&
          entries[rows[i].entry].screen_index == screen_index) {
        cursor = static_cast<int>(i);
        return;
      }
  }
};

inline ScreenTree tree_for(const Gallery &gallery,
                           const std::vector<std::string> &names) {
  ScreenTree tree;
  const auto index_of = [&](std::string_view name) {
    const auto it = std::find(names.begin(), names.end(), name);
    return it == names.end() ? -1 : static_cast<int>(it - names.begin());
  };
  for (const Screen *screen : gallery.grouped())
    tree.entries.push_back({screen->name,
                            gallery.category_of(screen->category),
                            screen->description, index_of(screen->name)});
  tree.rebuild();
  return tree;
}

} // namespace gallery
} // namespace afterhours

#define AFTER_HOURS_GALLERY_SCREEN(flag_name, category, description,          \
                                   system_type)                                \
  static struct GalleryRegistrar_##flag_name {                                 \
    GalleryRegistrar_##flag_name() {                                           \
      afterhours::gallery::default_gallery().add<system_type>(                \
          #flag_name, category, description);                                  \
    }                                                                          \
  } gallery_registrar_##flag_name;
