// The none backend answered is_font_loaded and font_has_glyph with a
// constant false, and its loaders discarded the path and the bytes, so a
// headless run could not ask what a face draws. A consumer keeping a span
// literal when the prose faces lack the glyphs its set form needs was right
// headed and read as "nothing is covered" here: the formula stayed as
// source, and the unit test that read the TTF itself passed. Nothing said
// the backend could not answer, because false is also the honest answer
// for a glyph a face lacks.

#include "ui_test_harness.h"

#include <filesystem>

using namespace afterhours;
using namespace afterhours::ui;

namespace {
std::string fixture(const char *name) {
  return (std::filesystem::path(AFTERHOURS_TEST_FIXTURES) / name).string();
}
const char *atkinson() {
  static const std::string path = fixture("AtkinsonHyperlegible-Regular.ttf");
  return path.c_str();
}
const char *archivo() {
  static const std::string path = fixture("ArchivoNarrow-Regular.ttf");
  return path.c_str();
}
} // namespace

TEST(a_real_face_is_loaded_and_says_what_it_covers) {
  const Font font = load_font_from_file(atkinson());
  CHECK(is_font_loaded(font));
  CHECK(font_has_glyph(font, 'A'));
  CHECK(font_has_glyph(font, 0x00E9)); // é
  // The formula from the gap, in the backend that could not answer it.
  CHECK(font_has_glyph(font, 0x03C0)); // π
  CHECK(font_has_glyph(font, 0x00B2)); // ²
  CHECK(!font_has_glyph(font, 0x2603)); // snowman
  CHECK(!font_has_glyph(font, 0x21B5));
  CHECK(!font_has_glyph(font, -1));
}

// Identity is the design work here: every face used to be the same empty
// handle, so two faces could not disagree about anything.
TEST(two_faces_disagree_and_the_same_face_is_the_same_face) {
  const Font a = load_font_from_file(atkinson());
  const Font b = load_font_from_file(archivo());
  CHECK(!font_same_face(a, b));
  CHECK(!font_has_glyph(a, 0x014D)); // ō
  CHECK(font_has_glyph(b, 0x014D));
  CHECK(font_same_face(a, load_font_from_file(atkinson())));
  CHECK(font_same_face(a, load_font_at_display_size(atkinson(), 32)));
  CHECK(font_same_face(a, load_font_for_string("πr²", atkinson())));
  int codepoints[] = {'A', 0x03C0};
  CHECK(font_same_face(
      a, load_font_from_file_with_codepoints(atkinson(), codepoints, 2)));
}

TEST(through_the_font_manager_which_is_where_it_was_asked) {
  FontManager fonts;
  fonts.load_font("prose", atkinson());
  fonts.load_font("narrow", archivo());
  CHECK(fonts.has_glyph("prose", 0x03C0));
  CHECK(!fonts.has_glyph("prose", 0x2603));
  CHECK(fonts.has_glyph("narrow", 0x014D));
  CHECK(!fonts.has_glyph("prose", 0x014D));
  const auto missing = fonts.missing_codepoints("prose", "A\xE2\x98\x83");
  CHECK(missing.size() == 1 && missing[0] == 0x2603);
}

TEST(memory_keeps_coverage_after_the_bytes_are_gone) {
  std::vector<unsigned char> bytes;
  CHECK(font_coverage::read_file(atkinson(), bytes));
  const Font embedded = load_font_from_memory(
      bytes.data(), static_cast<int>(bytes.size()), "embedded-atkinson");
  bytes.assign(bytes.size(), 0);
  CHECK(is_font_loaded(embedded));
  CHECK(font_has_glyph(embedded, 0x03C0));
  CHECK(!font_has_glyph(embedded, 0x2603));
  // Keyed by name, as sokol keys fontstash.
  CHECK(font_same_face(embedded, load_font_from_memory(
                                      bytes.data(),
                                      static_cast<int>(bytes.size()),
                                      "embedded-atkinson")));
  CHECK(!font_same_face(embedded, load_font_from_file(atkinson())));
}

TEST(what_is_not_a_face_is_not_loaded) {
  CHECK(!is_font_loaded(Font{}));
  CHECK(!font_has_glyph(Font{}, 'A'));
  CHECK(!is_font_loaded(load_font_from_file("/nonexistent/font.ttf")));
  CHECK(!is_font_loaded(load_font_from_file(nullptr)));
  CHECK(!is_font_loaded(load_font_from_memory(nullptr, 0, "nothing")));
  const unsigned char page[] = "<html>404 not found</html>";
  CHECK(!is_font_loaded(load_font_from_memory(
      page, static_cast<int>(sizeof(page)), "error-page")));
}

// A collection is a real face whose cmap font_coverage does not parse.
// Unknown is not missing, which is the rule sokol states for a face with no
// recorded cmap, and the opposite of what this backend used to say about
// everything.
TEST(an_unreadable_cmap_is_unknown_rather_than_missing) {
  unsigned char collection[64] = {'t', 't', 'c', 'f'};
  const Font font = load_font_from_memory(
      collection, static_cast<int>(sizeof(collection)), "a-collection");
  CHECK(is_font_loaded(font));
  CHECK(font_has_glyph(font, 'A'));
  CHECK(font_has_glyph(font, 0x2603));
}

TEST(unloading_retires_the_face_and_never_reuses_its_id) {
  std::vector<unsigned char> bytes;
  CHECK(font_coverage::read_file(archivo(), bytes));
  Font font = load_font_from_memory(bytes.data(),
                                    static_cast<int>(bytes.size()), "gone");
  const Font stale = font;
  CHECK(is_font_loaded(font));
  unload_font(font);
  CHECK(!is_font_loaded(font));
  CHECK(!is_font_loaded(stale));
  CHECK(!font_has_glyph(stale, 'A'));

  const Font again = load_font_from_memory(
      bytes.data(), static_cast<int>(bytes.size()), "gone");
  CHECK(is_font_loaded(again));
  CHECK(!font_same_face(again, stale));
}

int main() { return ui_test::run_registered_tests("none font coverage"); }
