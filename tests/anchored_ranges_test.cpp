#include <cstdio>
#include <string>
#include <vector>

#include <afterhours/src/plugins/ui/text_input/anchored_ranges.h>

using namespace afterhours::text_input;

static int checks_run = 0, checks_passed = 0;
static void check(bool cond, const std::string &what) {
  ++checks_run;
  if (cond)
    ++checks_passed;
  else
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

// The donor policies, over the range [5, 10).
static RangePolicy style() {
  return {Gravity::Right, Gravity::Right, InteriorInsert::Expand,
          OverlappingDelete::Clip};
}
static RangePolicy link() {
  return {Gravity::Left, Gravity::Left, InteriorInsert::Expand,
          OverlappingDelete::Clip};
}
static RangePolicy mark() { return {}; }
static RangePolicy chip() {
  return {Gravity::Right, Gravity::Left, InteriorInsert::KeepLength,
          OverlappingDelete::Drop};
}

struct Case {
  const char *what;
  RangePolicy policy;
  TextEdit edit;
  bool alive;
  size_t start, end;
};

int main() {
  const std::string ins = "XYZ";
  const Case cases[] = {
      {"insert before shifts a style", style(), TextEdit::insert(0, ins), true, 8, 13},
      {"insert at a style's start stays outside it", style(), TextEdit::insert(5, ins), true, 8, 13},
      {"insert inside a style grows it", style(), TextEdit::insert(7, ins), true, 5, 13},
      {"insert at a style's end keeps styling", style(), TextEdit::insert(10, ins), true, 5, 13},
      {"insert after leaves a style", style(), TextEdit::insert(12, ins), true, 5, 10},
      {"insert at a link's start joins the link", link(), TextEdit::insert(5, ins), true, 5, 13},
      {"insert inside a link grows it", link(), TextEdit::insert(7, ins), true, 5, 13},
      {"insert at a link's end stays plain", link(), TextEdit::insert(10, ins), true, 5, 10},
      {"insert before shifts a link", link(), TextEdit::insert(2, ins), true, 8, 13},
      {"insert at a delete mark's start shifts it", mark(), TextEdit::insert(5, ins), true, 8, 13},
      {"insert inside a delete mark does not extend it", mark(), TextEdit::insert(7, ins), true, 5, 10},
      {"insert at a delete mark's end inserts after it", mark(), TextEdit::insert(10, ins), true, 5, 10},
      {"delete before shifts left", style(), TextEdit::remove(0, 3), true, 2, 7},
      {"delete ending exactly at the start shifts left", style(), TextEdit::remove(2, 3), true, 2, 7},
      {"delete overlapping the head clips it", style(), TextEdit::remove(3, 4), true, 3, 6},
      {"delete strictly inside shrinks it", style(), TextEdit::remove(6, 2), true, 5, 8},
      {"delete overlapping the tail clips it", style(), TextEdit::remove(8, 5), true, 5, 8},
      {"delete covering it kills it", style(), TextEdit::remove(3, 10), false, 3, 3},
      {"delete of exactly the range kills it", link(), TextEdit::remove(5, 5), false, 5, 5},
      {"delete after leaves it", style(), TextEdit::remove(10, 4), true, 5, 10},
      {"a chip drops on any overlapping delete", chip(), TextEdit::remove(9, 1), false, 5, 10},
      {"a chip shifts for a delete before it", chip(), TextEdit::remove(0, 2), true, 3, 8},
      {"replace inside a style is delete then insert", style(), TextEdit::replace(6, 2, ins), true, 5, 11},
      {"replace before a mark shifts by the delta", mark(), TextEdit::replace(0, 2, ins), true, 6, 11},
      {"replace covering a mark does not revive it", mark(), TextEdit::replace(4, 8, ins), false, 4, 4},
      {"an empty edit changes nothing", style(), TextEdit::insert(5, ""), true, 5, 10},
  };
  for (const Case &c : cases) {
    AnchoredRange r(5, 10, c.policy);
    const bool kept = r.apply(c.edit);
    check(kept == c.alive && r.alive == c.alive, c.what);
    check(r.start == c.start && r.end == c.end,
          std::string(c.what) + " (offsets " + std::to_string(r.start) + ".." +
              std::to_string(r.end) + ")");
  }

  check(!AnchoredRange(4, 4).alive, "an empty range is not alive");
  check(AnchoredRange(10, 5).start == 5, "a backwards range is ordered");

  // Bookmarks ride an insert at their offset; record anchors stay put.
  AnchoredPoint bookmark{5, Gravity::Right};
  bookmark.apply(TextEdit::insert(5, ins));
  check(bookmark.offset == 8, "a bookmark shifts on insert at its offset");
  AnchoredPoint record{5, Gravity::Left};
  record.apply(TextEdit::insert(5, ins));
  check(record.offset == 5, "a record anchor stays on insert at its offset");
  record.apply(TextEdit::insert(0, ins));
  check(record.offset == 8, "a record anchor shifts for an insert before it");
  AnchoredPoint covered{7, Gravity::Right};
  covered.apply(TextEdit::remove(4, 8));
  check(covered.offset == 4, "a covered point clamps to the deletion start");
  AnchoredPoint after{12, Gravity::Left};
  after.apply(TextEdit::remove(4, 8));
  check(after.offset == 4, "a point at the deletion end shifts by its length");
  AnchoredPoint replaced{7, Gravity::Right};
  replaced.apply(TextEdit::replace(4, 8, ins));
  check(replaced.offset == 7, "a covered point ends after the replacement");

  // Verification through the pre-edit hook, on real text.
  std::string text = "the quick brown fox";
  AnchoredRange fox(16, 19, mark(), std::string("fox"));
  AnchoredRange quick(4, 9, style(), std::string("quick"));
  std::vector<AnchoredRange> marks{fox};
  int hook_calls = 0;
  std::string seen;
  const PreEditHook hook = [&](std::string_view before, const TextEdit &e) {
    ++hook_calls;
    seen = std::string(before);
    adjust_ranges(marks, e);
    quick.apply(e);
  };
  apply_text_edit(text, TextEdit::insert(0, "well, "), hook);
  check(seen == "the quick brown fox", "the hook sees the pre-edit text");
  check(marks.size() == 1 && marks[0].verify(text) &&
            text.substr(marks[0].start, 3) == "fox",
        "a mark follows its word and still verifies");
  apply_text_edit(text, TextEdit::insert(15, "er"), hook); // at the end of "quick"
  check(quick.verify(text) && quick.expected == "quicker",
        "an expanding range takes the inserted text into its expectation");

  // An edit the hook never saw (a swap, an external rewrite) goes quiet.
  text.replace(marks[0].start, 3, "cat");
  check(!marks[0].verify(text) && !marks[0].active() && marks[0].alive,
        "a mismatch deactivates the mark without killing it");
  text.replace(marks[0].start, 3, "fox");
  check(marks[0].verify(text) && marks[0].active(),
        "the mark speaks again when its text returns");

  // Clipping keeps the expectation in step, so a partial delete stays live.
  apply_text_edit(text, TextEdit::remove(marks[0].start, 1), hook);
  check(marks[0].verify(text) && marks[0].expected == "ox",
        "a clipped live mark verifies against what's left");

  // Undo is an ordinary inverse edit through the same hook.
  const std::string before = text;
  const size_t mark_start = marks[0].start;
  apply_text_edit(text, TextEdit::replace(6, 3, "a much longer"), hook);
  check(text != before && marks[0].verify(text), "the edit moved the mark");
  apply_text_edit(text, TextEdit::replace(6, 13, "the"), hook);
  check(text == before && marks[0].start == mark_start && marks[0].verify(text),
        "the inverse edit restores text and mark together");
  check(hook_calls == 5, "every mutation, undo included, fired the hook");

  apply_text_edit(text, TextEdit::remove(0, text.size()), hook);
  check(text.empty() && marks.empty(), "a covered mark leaves the list");

  // Negative cases the clamping has to survive.
  std::string small = "abc";
  apply_text_edit(small, TextEdit::remove(2, 99));
  apply_text_edit(small, TextEdit::insert(99, "z"));
  check(small == "abz", "edits past the end clamp instead of throwing");
  AnchoredRange stale(0, 3, mark(), std::string("abc"));
  check(!stale.verify("ab"), "a range past the end of the text is quiet");
  AnchoredRange wrong_length(0, 3, mark(), std::string("ab"));
  check(!wrong_length.verify("abc"), "an expectation of the wrong length is quiet");
  check(AnchoredRange(0, 3).verify("anything"),
        "verification is opt-in: no expectation, no opinion");
  std::string self = "abcabc";
  apply_text_edit(self, TextEdit::replace(0, 3, std::string_view(self).substr(3)));
  check(self == "abcabc", "an insertion that views the buffer survives the edit");

  printf("anchored_ranges_test: %d/%d\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
