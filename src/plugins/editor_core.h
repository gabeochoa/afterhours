#pragma once

#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <utility>

#include "../core/entity.h"
#include "command_history.h"

namespace afterhours::editor {

template <typename State, typename Id = EntityID> struct EditorCore {
  CommandHistory<State> history;

  explicit EditorCore(std::size_t max_depth = 100) : history(max_depth) {}

  void select(Id id, bool additive = false) {
    if (!additive) selection.clear();
    selection.insert(id);
    primary_id = id;
  }

  void toggle(Id id) {
    if (selection.erase(id)) {
      if (primary_id == id)
        primary_id = selection.empty() ? std::nullopt
                                      : std::optional<Id>(*selection.begin());
    } else {
      selection.insert(id);
      primary_id = id;
    }
  }

  void deselect(Id id) { toggle_off(id); }

  void clear_selection() { selection.clear(); primary_id.reset(); }

  [[nodiscard]] bool is_selected(Id id) const { return selection.contains(id); }

  [[nodiscard]] const std::set<Id> &selected() const { return selection; }

  [[nodiscard]] std::optional<Id> primary() const { return primary_id; }

  [[nodiscard]] std::size_t selection_size() const { return selection.size(); }

  void execute(typename CommandHistory<State>::CommandPtr cmd, State &state) {
    history.execute(std::move(cmd), state);
  }

  void record(typename CommandHistory<State>::CommandPtr cmd) {
    history.push(std::move(cmd));
  }

  void mark_dirty() { uncommanded_dirty = true; }

  bool undo(State &state) { return history.undo(state); }

  bool redo(State &state) { return history.redo(state); }

  [[nodiscard]] bool dirty() const {
    return uncommanded_dirty ||
           history.branch_generation() != saved_branch_generation ||
           history.undo_count() != saved_undo_count;
  }

  [[nodiscard]] bool can_undo() const { return history.can_undo(); }

  [[nodiscard]] bool can_redo() const { return history.can_redo(); }

  [[nodiscard]] std::string undo_label() const {
    return history.next_undo_description();
  }

  [[nodiscard]] std::string redo_label() const {
    return history.next_redo_description();
  }

  void mark_saved() {
    saved_branch_generation = history.branch_generation();
    saved_undo_count = history.undo_count();
    uncommanded_dirty = false;
  }

private:
  void toggle_off(Id id) {
    if (!selection.erase(id)) return;
    if (primary_id == id)
      primary_id = selection.empty() ? std::nullopt
                                    : std::optional<Id>(*selection.begin());
  }

  std::set<Id> selection;
  std::optional<Id> primary_id;
  std::size_t saved_branch_generation = 0;
  std::size_t saved_undo_count = 0;
  bool uncommanded_dirty = false;
};

} // namespace afterhours::editor
