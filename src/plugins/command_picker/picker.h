#pragma once

#include "../fuzzy_match.h"
#include "../terminal/console.h"

namespace afterhours::command_picker {

struct Entry {
  std::string command;
  std::string label;
  std::string category;
  std::string shortcut;
};

namespace detail {

// Typing a space shouldn't demand one in the label, so the picker strips it.
inline std::string without_whitespace(std::string_view query) {
  std::string out;
  for (char c : query)
    if (std::string_view(" \t\n\r\f\v").find(c) == std::string_view::npos)
      out += c;
  return out;
}

}

class Picker {
 public:
  std::string query;
  terminal::Result result;

  explicit Picker(std::vector<Entry> entries = {}) { set_entries(std::move(entries)); }

  void set_entries(std::vector<Entry> entries) {
    entries_ = std::move(entries);
    for (auto &entry : entries_)
      if (entry.label.empty()) entry.label = entry.command;
    dirty_ = true;
  }

  bool refresh() {
    if (!dirty_ && previous_query_ == query) return false;
    dirty_ = false;
    previous_query_ = query;
    result = {};
    selected_ = 0;
    matches_.clear();
    ranges_by_match.clear();
    const std::string wanted = detail::without_whitespace(query);
    struct Ranked {
      int score;
      size_t index;
      std::vector<fuzzy::Range> ranges;
    };
    std::vector<Ranked> ranked;
    for (size_t i = 0; i < entries_.size(); ++i) {
      const auto &entry = entries_[i];
      const auto label = fuzzy::match(wanted, entry.label);
      const auto command = fuzzy::match(wanted, entry.command);
      const auto category = fuzzy::match(wanted, entry.category);
      if (!label && !command && !category) continue;
      const auto score = [](const std::optional<fuzzy::Match> &found) {
        return found ? found->score : -100000;
      };
      ranked.push_back({std::max({score(label), score(command), score(category)}), i,
                        label ? label->ranges : std::vector<fuzzy::Range>{}});
    }
    std::stable_sort(ranked.begin(), ranked.end(), [&](const auto &a, const auto &b) {
      if (a.score != b.score) return a.score > b.score;
      const auto &left = entries_[a.index];
      const auto &right = entries_[b.index];
      if (left.category != right.category) return left.category < right.category;
      return left.label < right.label;
    });
    for (auto &found : ranked) {
      matches_.push_back(found.index);
      ranges_by_match.push_back(std::move(found.ranges));
    }
    return true;
  }

  size_t count() const { return matches_.size(); }
  size_t selected() const { return selected_; }
  const Entry &entry(size_t match) const { return entries_.at(matches_.at(match)); }
  const std::vector<fuzzy::Range> &label_ranges(size_t match) const {
    return ranges_by_match.at(match);
  }

  void select(size_t match) {
    if (match >= count()) return;
    selected_ = match;
    result = {};
  }

  void move(bool next) {
    if (!count()) return;
    select(next ? (selected_ + 1) % count() : (selected_ + count() - 1) % count());
  }

  bool activate(terminal::Console &console) {
    refresh();
    if (!count()) return false;
    const auto command = entry(selected_).command;
    const auto parsed = terminal::detail::parse(command);
    if (!parsed.error.empty() || parsed.words.empty()) {
      result = {parsed.error.empty() ? "Empty command" : parsed.error, false};
      return false;
    }
    if (const auto reason = console.command_unavailable_reason(parsed.words.front())) {
      result = {"Unavailable: " + *reason, false};
      return false;
    }
    if (console.execution == terminal::Execution::Queued) {
      const bool queued = console.enqueue(command);
      result = {queued ? "Queued: " + command : "Unable to queue command", queued};
      return queued;
    }
    result = console.execute(command);
    return result.success;
  }

 private:
  std::vector<Entry> entries_;
  std::vector<size_t> matches_;
  std::vector<std::vector<fuzzy::Range>> ranges_by_match;
  size_t selected_ = 0;
  std::string previous_query_;
  bool dirty_ = true;
};

}
