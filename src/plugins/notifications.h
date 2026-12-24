#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace afterhours::notifications {

using Id = std::uint64_t;

struct Notice {
  std::string sender;
  std::vector<std::string> lines;
  int priority = 0;
  std::string key;
  float duration = 3.0f;
};

struct Item {
  Id id = 0;
  Notice notice;
  float elapsed = 0.0f;
  bool paused = false;
  std::uint64_t sequence = 0; // posting order, bumped by a replacement

  const std::string &sender() const { return notice.sender; }
  const std::vector<std::string> &lines() const { return notice.lines; }
  int priority() const { return notice.priority; }
  bool permanent() const { return notice.duration <= 0.0f; }
  bool expired() const { return !permanent() && elapsed >= notice.duration; }
  float remaining() const {
    return permanent() ? 0.0f : std::max(0.0f, notice.duration - elapsed);
  }
  float progress() const {
    return permanent()
               ? 0.0f
               : std::clamp(elapsed / notice.duration, 0.0f, 1.0f);
  }
};

struct Queue {
  std::size_t max_visible = 3;

  Queue() = default;
  explicit Queue(std::size_t max_visible_) : max_visible(max_visible_) {}

  Id post(Notice notice) {
    if (!notice.key.empty()) {
      for (Item &item : items_) {
        if (item.notice.key != notice.key) continue;
        item.notice = std::move(notice);
        item.elapsed = 0.0f;
        item.paused = false;
        item.sequence = next_sequence_++;
        return item.id;
      }
    }
    Item item;
    item.id = next_id_++;
    item.sequence = next_sequence_++;
    item.notice = std::move(notice);
    items_.push_back(std::move(item));
    return items_.back().id;
  }
  Id post(std::string sender, std::string line, float duration = 3.0f) {
    return post(Notice{.sender = std::move(sender),
                       .lines = {std::move(line)},
                       .duration = duration});
  }

  // Waiting items do not age; replacement keeps its id.
  std::vector<const Item *> visible() const {
    std::vector<const Item *> out;
    for (const Item &item : items_) out.push_back(&item);
    std::sort(out.begin(), out.end(), [](const Item *a, const Item *b) {
      if (a->priority() != b->priority()) return a->priority() > b->priority();
      return a->sequence < b->sequence;
    });
    if (out.size() > max_visible) out.resize(max_visible);
    return out;
  }
  const Item *current() const {
    const auto v = visible();
    return v.empty() ? nullptr : v.front();
  }
  const std::vector<Item> &items() const { return items_; }
  std::size_t size() const { return items_.size(); }
  bool empty() const { return items_.empty(); }

  const Item *find(Id id) const {
    for (const Item &item : items_)
      if (item.id == id) return &item;
    return nullptr;
  }
  const Item *find_key(const std::string &key) const {
    if (key.empty()) return nullptr;
    for (const Item &item : items_)
      if (item.notice.key == key) return &item;
    return nullptr;
  }

  bool dismiss(Id id) {
    return std::erase_if(items_, [&](const Item &i) { return i.id == id; }) > 0;
  }
  bool dismiss_key(const std::string &key) {
    const Item *item = find_key(key);
    return item && dismiss(item->id);
  }
  bool set_paused(Id id, bool paused) {
    for (Item &item : items_)
      if (item.id == id) { item.paused = paused; return true; }
    return false;
  }
  void clear() { items_.clear(); }

  void update(float dt) {
    if (dt < 0.0f) dt = 0.0f;
    std::vector<Id> on_screen;
    for (const Item *item : visible()) on_screen.push_back(item->id);
    for (Item &item : items_) {
      if (item.paused || std::find(on_screen.begin(), on_screen.end(),
                                   item.id) == on_screen.end())
        continue;
      item.elapsed += dt;
    }
    std::erase_if(items_, [](const Item &i) { return i.expired(); });
  }

private:
  std::vector<Item> items_;
  Id next_id_ = 1;
  std::uint64_t next_sequence_ = 1;
};

} // namespace afterhours::notifications
