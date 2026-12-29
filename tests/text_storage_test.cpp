#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include <afterhours/src/plugins/ui/text_input/state.h>
#include <afterhours/src/plugins/ui/text_input/storage.h>

using namespace afterhours::text_input;

static int checks_run = 0, checks_passed = 0;
static void check(bool cond, const std::string &what) {
  ++checks_run;
  if (cond) ++checks_passed;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
static std::string chunks_of(const GapBufferStorage &g, int *count = nullptr) {
  std::string out;
  g.for_each_chunk([&](std::string_view c) { out += c; if (count) ++*count; });
  return out;
}

int main() {
  // Differential against std::string, seeded. Pieces include multi-byte text
  // and edits land on boundary offsets, which is what the editing ops hand
  // storage: a byte buffer has no opinion about UTF-8.
  const std::vector<std::string> pieces = {
      "a", "hello ", "\n", "é", "日本語", "🎉", "e\xcc\x81", "the quick brown fox ",
      std::string(500, 'x'), "", "—", "tail"};
  std::mt19937 rng(1219);
  bool same = true, pieces_same = true;
  for (int trial = 0; trial < 40 && same; ++trial) {
    std::string reference;
    GapBufferStorage gap;
    std::vector<size_t> boundaries{0};
    for (int step = 0; step < 300; ++step) {
      const size_t at = boundaries[rng() % boundaries.size()];
      if (rng() % 3 == 0 && reference.size() > at) {
        // Erase to another known boundary so text stays valid.
        std::vector<size_t> later;
        for (size_t b : boundaries) if (b > at) later.push_back(b);
        const size_t to = later.empty() ? reference.size() : later[rng() % later.size()];
        reference.erase(at, to - at);
        gap.erase(at, to - at);
      } else {
        const std::string &piece = pieces[rng() % pieces.size()];
        reference.insert(at, piece);
        gap.insert(at, piece);
      }
      boundaries = {0};
      for (size_t i = 0; i < reference.size(); ++i)
        if ((static_cast<unsigned char>(reference[i]) & 0xc0) != 0x80 && i)
          boundaries.push_back(i);
      boundaries.push_back(reference.size());
      if (gap.size() != reference.size() || chunks_of(gap) != reference) {
        same = false;
        break;
      }
      if (step % 37 == 0 && !reference.empty()) {
        const size_t from = rng() % reference.size();
        const size_t len = rng() % (reference.size() - from + 1);
        pieces_same &= gap.substr(from, len) == reference.substr(from, len);
        pieces_same &= gap.at(from) == reference[from];
        pieces_same &= gap.flattened() == reference;
      }
    }
  }
  check(same, "40x300 seeded edits match std::string byte for byte");
  check(pieces_same, "substr, at and flattened agree along the way");

  // A large document, edited at the caret: the gap is already there, so no
  // gap move, no reallocation, and the chunks are the buffer itself.
  std::string large;
  for (int i = 0; i < 20000; ++i) large += "0123456789";
  GapBufferStorage doc(large);
  doc.insert(100000, "X");
  const size_t moves = doc.gap_moves(), reallocs = doc.reallocations();
  const size_t capacity = doc.capacity();
  for (int i = 0; i < 500; ++i) doc.insert(100001 + i, "y");
  for (int i = 0; i < 250; ++i) doc.erase(100500 - i, 1);
  check(doc.gap_moves() == moves, "editing at the caret never moves the gap");
  check(doc.reallocations() == reallocs && doc.capacity() == capacity,
        "and never reallocates the document");
  check(doc.gap_offset() == 100251, "the gap sits where the caret left it");
  int count = 0;
  const std::string whole = chunks_of(doc, &count);
  check(count == 2 && whole.size() == doc.size() &&
            whole.substr(100000, 3) == "Xyy", "two chunks cover the document");

  // The flattened cache is one copy per mutation, and it knows when it's stale.
  GapBufferStorage g(std::string("hello world"));
  check(g.flattened() == "hello world", "flatten");
  const char *first = g.flattened().data();
  check(g.flattened().data() == first, "a second reader gets the cache");
  g.insert(5, ",");
  check(g.flattened() == "hello, world", "a mutation invalidates it");
  g.erase(0, 6);
  check(g.flattened() == " world" && g.substr(1, 99) == "world", "clamped substr");
  g.insert(99, "!");
  check(g.flattened() == " world!", "an insert past the end clamps");
  g.erase(99, 99);
  check(g.size() == 7 && g.at(99) == '\0', "out-of-range erase and at are safe");
  g.clear();
  check(g.empty() && g.flattened().empty() && chunks_of(g).empty(), "clear");
  g.insert(0, "again");
  check(g.flattened() == "again", "and the buffer works again");

  // Inserting a view of our own chunks can't be undone by moving the gap.
  GapBufferStorage self(std::string("abc"));
  self.insert(0, "Z"); // gap at 1, so "abc" is the second chunk
  std::string_view tail;
  self.for_each_chunk([&](std::string_view c) { if (c == "abc") tail = c; });
  self.insert(0, tail);
  check(self.flattened() == "abcZabc", "inserting our own chunk survives");

  StringStorage plain(std::string("text"));
  check(plain.flattened().data() == plain.data.data() &&
            plain.substr(1, 2) == "ex" && plain.str() == "text",
        "the common path is a view, not a copy");
  plain.insert(99, "!");
  plain.erase(99, 99);
  check(plain.flattened() == "text!", "string storage clamps the same way");

  // The state and its selection run over the gap buffer unchanged.
  HasTextInputStateT<GapBufferStorage> field(std::string("the quick fox"), 0);
  field.selection_anchor = 4;
  field.cursor_position = 9;
  check(field.selected_text() == "quick" && field.text_size() == 13,
        "selection copies only the selection");
  field.push_undo_snapshot();
  field.storage.insert(13, "!");
  check(field.text() == "the quick fox!" && field.undo() &&
            field.text() == "the quick fox", "undo over a gap buffer");

  printf("text_storage_test: %d/%d\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}
