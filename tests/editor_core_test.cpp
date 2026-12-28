#include <cstdio>
#include <string>

#include <afterhours/src/plugins/editor_core.h>

using namespace afterhours;

static int checks_run = 0, checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) checks_passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

struct World { std::string log; };
using Ed = editor::EditorCore<World>;

static auto add(char c) {
  return make_command<World>(
      [c](World &w) { w.log += c; },
      [](World &w) { w.log.pop_back(); }, std::string("add ") + c);
}

struct MergeAdd : Command<World> {
  std::string chars;
  explicit MergeAdd(char c) : chars(1, c) {}
  void execute(World &w) override { w.log += chars; }
  void undo(World &w) override { w.log.resize(w.log.size() - chars.size()); }
  std::string description() const override { return "merge-add " + chars; }
  bool can_merge_with(const Command<World> &other) const override {
    return dynamic_cast<const MergeAdd *>(&other) != nullptr;
  }
  void merge_with(Command<World> &other) override {
    chars += static_cast<MergeAdd &>(other).chars;
  }
};

static auto merge_add(char c) { return std::make_unique<MergeAdd>(c); }

int main() {
  {
    Ed ed; World w;
    check(!ed.dirty() && !ed.primary(), "starts clean, no primary");
    ed.select(3); ed.select(5, true);
    check(ed.is_selected(3) && ed.is_selected(5) && ed.selection_size() == 2,
          "additive select keeps both");
    check(ed.primary() == 5, "primary is last selected");
    check(!ed.dirty(), "selection does not dirty");
    ed.select(7);
    check(ed.selection_size() == 1 && ed.primary() == 7, "plain select replaces");
    ed.toggle(7);
    check(ed.selection_size() == 0 && !ed.primary(), "toggle off clears primary");
    ed.select(1); ed.select(2, true); ed.deselect(2);
    check(ed.primary() == 1, "primary falls back to a remaining id");
    ed.clear_selection();
    check(ed.selection_size() == 0, "clear_selection empties");
    (void)w;
  }
  {
    Ed ed(2); World w;
    ed.execute(add('a'), w); ed.execute(add('b'), w);
    check(w.log == "ab" && ed.dirty() && ed.undo_label() == "add b", "do a,b");
    check(ed.undo(w) && w.log == "a", "undo b first");
    check(ed.redo(w) && w.log == "ab", "redo b");
    check(ed.undo(w) && ed.undo(w) && w.log.empty(), "undo both");
    check(ed.redo(w) && w.log == "a", "redo a");
    ed.execute(add('c'), w);
    check(w.log == "ac" && !ed.can_redo(), "new edit truncates redo");
    ed.execute(add('d'), w);
    check(ed.history.undo_count() == 2, "history bounded at depth 2");
    check(ed.undo(w) && ed.undo(w) && !ed.undo(w), "only 2 undos kept");
  }
  {
    Ed ed; World w;
    ed.execute(add('x'), w);
    ed.mark_saved();
    check(!ed.dirty(), "mark_saved clears dirty");
    check(ed.undo(w) && ed.dirty(), "undo past save point dirties");
    check(ed.redo(w) && !ed.dirty(), "redo back to save point is clean");
    ed.mark_dirty();
    check(ed.dirty(), "mark_dirty flags an uncommanded edit");
  }
  {
    Ed ed;
    const EntityID id = 42;
    ed.select(id);
    check(ed.primary() == id && ed.is_selected(id), "real EntityID selects");
  }
  {
    Ed ed; World w;
    ed.execute(add('a'), w); ed.mark_saved();
    check(ed.undo(w) && ed.dirty(), "branch setup: undo past save dirties");
    ed.execute(add('b'), w);
    check(w.log == "b" && ed.dirty() && !ed.can_redo(),
          "branch past save stays dirty at the saved depth");
    check(ed.undo(w) && w.log.empty() && ed.dirty(),
          "undoing the branched edit does not restore the save point");
  }
  {
    Ed ed; World w;
    ed.execute(add('x'), w); ed.mark_saved(); ed.mark_dirty();
    check(ed.undo(w) && ed.dirty(), "mark_dirty survives undo to the save point");
    check(ed.redo(w) && w.log == "x" && ed.dirty(),
          "mark_dirty survives redo to the save point");
    ed.mark_saved();
    check(!ed.dirty() && ed.undo(w) && ed.dirty() && ed.redo(w) && !ed.dirty(),
          "mark_saved clears sticky dirty and the save point round-trips");
  }
  {
    Ed ed(2); World w;
    ed.execute(add('a'), w); ed.execute(add('b'), w); ed.mark_saved();
    ed.execute(add('c'), w);
    check(w.log == "abc" && ed.history.undo_count() == 2 && ed.dirty(),
          "evicting push dirties at the same undo depth");
    ed.mark_saved();
    check(ed.undo(w) && ed.dirty() && ed.redo(w) && !ed.dirty(),
          "save after eviction round-trips");
  }
  {
    Ed ed(2); World w;
    ed.execute(add('a'), w); ed.mark_saved();
    ed.execute(add('b'), w); ed.execute(add('c'), w);
    check(ed.undo(w) && ed.undo(w) && w.log == "a" && ed.dirty(),
          "content restored after its save point was evicted stays dirty");
  }
  {
    Ed ed; World w;
    ed.execute(merge_add('a'), w); ed.mark_saved();
    ed.execute(merge_add('b'), w);
    check(w.log == "ab" && ed.history.undo_count() == 1 && ed.dirty(),
          "merging push dirties at the same undo depth");
    check(ed.undo(w) && w.log.empty() && ed.dirty(),
          "undo of merged command does not restore the save point");
    check(ed.redo(w) && w.log == "ab" && ed.dirty(),
          "redo returns to the merged state, still dirty vs pre-merge save");
    ed.mark_saved();
    check(ed.undo(w) && ed.dirty() && ed.redo(w) && !ed.dirty(),
          "save after merge round-trips");
  }
  {
    Ed ed; World w;
    ed.execute(add('a'), w); ed.history.clear();
    check(ed.dirty(), "clearing history does not alias the initial save point");
  }
  printf("editor_core_test: %d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
