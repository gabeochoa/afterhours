#include <afterhours/src/plugins/command_picker/picker.h>
#include <afterhours/src/plugins/fuzzy_match.h>

#include <cassert>
#include <string>

using namespace afterhours;

static std::vector<fuzzy::Range> ranges(std::string_view query, std::string_view text) {
  const auto found = fuzzy::match(query, text);
  assert(found);
  return found->ranges;
}

int main() {
  using R = fuzzy::Range;
  assert(ranges("save", "Save As...") == (std::vector<R>{{0, 4}}));
  assert(ranges("sa", "Save As...") == (std::vector<R>{{0, 2}}));
  assert(fuzzy::match("sa", "Save")->score > fuzzy::match("sa", "Save As...")->score);
  assert(ranges("sv", "Save document") == (std::vector<R>{{0, 1}, {2, 3}}));
  assert(ranges("WW", "word wrap") == (std::vector<R>{{0, 1}, {5, 6}}));
  // The late pair beats the scattered early letters a greedy scan would take.
  assert(ranges("ab", "xaxbxab") == (std::vector<R>{{5, 7}}));
  assert(ranges("fm", "src/fuzzy_match.h") == (std::vector<R>{{4, 5}, {10, 11}}));
  assert(ranges("cb", "camelBack") == (std::vector<R>{{0, 1}, {5, 6}}));

  const int prefix = fuzzy::match("sa", "Save")->score;
  const int boundary = fuzzy::match("sa", "File Save")->score;
  const int scattered = fuzzy::match("sa", "xsxa")->score;
  assert(prefix > boundary && boundary > scattered);
  assert(fuzzy::match("save", "Save")->score > fuzzy::match("save", "Save As...")->score);

  // "café ☕": é is bytes 3-5 and the cup is 6-9, so no range may start inside.
  const std::string cafe = "caf\xC3\xA9 \xE2\x98\x95";
  assert(ranges("\xC3\xA9", cafe) == (std::vector<R>{{3, 5}}));
  assert(ranges("\xE2\x98\x95", cafe) == (std::vector<R>{{6, 9}}));
  assert(ranges("c\xE2\x98\x95", cafe) == (std::vector<R>{{0, 1}, {6, 9}}));
  assert(!fuzzy::match("\xC3\x89", cafe));
  assert(!fuzzy::match("\xA9", cafe));

  const auto empty = fuzzy::match("", "anything");
  assert(empty && empty->score == 0 && empty->ranges.empty());
  assert(fuzzy::match("", ""));
  assert(!fuzzy::match("a", ""));
  assert(!fuzzy::match("ba", "ab"));
  assert(!fuzzy::match("toolong", "short"));
  assert(!fuzzy::match("zz", "Save"));

  command_picker::Picker picker{{
      {"save_as", "Save As...", "File", "F12"},
      {"save", "Save", "File", "Ctrl+S"},
      {"word_wrap", "Word wrap", "View", ""},
      {"zqx", "Unrelated label", "View", ""}}};
  picker.refresh();
  assert(picker.count() == 4 && picker.label_ranges(0).empty());
  picker.query = "save";
  picker.refresh();
  assert(picker.count() == 2 && picker.entry(0).command == "save");
  assert(picker.label_ranges(0) == (std::vector<R>{{0, 4}}));
  picker.query = "save as";
  picker.refresh();
  assert(picker.count() == 1 && picker.entry(0).command == "save_as");
  picker.query = "ww";
  picker.refresh();
  assert(picker.count() == 1);
  assert(picker.label_ranges(0) == (std::vector<R>{{0, 1}, {5, 6}}));
  // A command-only hit has nothing to highlight in the label.
  picker.query = "zqx";
  picker.refresh();
  assert(picker.count() == 1 && picker.label_ranges(0).empty());
  picker.query = "   ";
  picker.refresh();
  assert(picker.count() == 4);
  picker.query = "no match here";
  picker.refresh();
  assert(picker.count() == 0);
  return 0;
}
