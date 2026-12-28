// A family the manager knows about, hanabi #659.
#include "ui_test_harness.h"

#include <filesystem>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;
namespace uid = afterhours::ui::detail;
using colors::FontWeight;

namespace {
FontManager mono_and_sans() {
  FontManager fm;
  // The mono family from the gap: no semibold file, a bold that exists.
  fm.register_family_font("mono", 400, false, Font{});
  fm.register_family_font("mono", 700, false, Font{});
  fm.register_family_font("sans", 300, false, Font{});
  fm.register_family_font("sans", 400, false, Font{});
  fm.register_family_font("sans", 700, false, Font{});
  fm.register_family_font("sans", 400, true, Font{});
  fm.register_family_font("sans", 700, true, Font{});
  return fm;
}
} // namespace

TEST(semibold_mono_gets_the_bold_that_exists) {
  FontManager fm = mono_and_sans();
  const auto face = fm.resolved_face("mono", FontWeight::SemiBold);
  CHECK(face.has_value());
  if (!face) return;
  CHECK(face->weight == 700);
  CHECK(!face->exact());
  CHECK(face->requested_weight == 600);
  CHECK(fm.resolve_weighted("mono", FontWeight::SemiBold) == face->name);
  CHECK(fm.fonts.contains("mono"));
  CHECK(fm.fonts.contains("mono@bold"));
}

TEST(the_css_rule_not_plain_distance) {
  FontManager fm;
  for (int w : {300, 500, 700}) fm.register_family_font("f", w, false, Font{});
  CHECK(fm.resolved_face("f", 400, false)->weight == 500); // 400 looks at 500
  CHECK(fm.resolved_face("f", 600, false)->weight == 700); // heavier wins
  CHECK(fm.resolved_face("f", 350, false)->weight == 300); // lighter wins
  FontManager g;
  for (int w : {400, 700}) g.register_family_font("g", w, false, Font{});
  CHECK(g.resolved_face("g", 500, false)->weight == 400);
}

TEST(slant_first_so_bold_inside_a_quote_stays_italic) {
  FontManager fm = mono_and_sans();
  const auto bold_italic = fm.resolved_face("sans", 700, true);
  CHECK(bold_italic && bold_italic->exact());
  // No italic mono: the query says so rather than a settings screen guessing.
  const auto mono_italic = fm.resolved_face("mono", 400, true);
  CHECK(mono_italic && !mono_italic->italic && !mono_italic->exact());
  // Italic at the wrong weight beats upright at the right one.
  FontManager h;
  h.register_family_font("h", 400, false, Font{});
  h.register_family_font("h", 700, false, Font{});
  h.register_family_font("h", 400, true, Font{});
  const auto lean = h.resolved_face("h", 700, true);
  CHECK(lean && lean->italic && lean->weight == 400);
}

TEST(a_family_loads_from_paths_and_skips_a_missing_face) {
  FontManager fm;
  const std::string roboto =
      (std::filesystem::path(__FILE__).parent_path().parent_path() /
       "src/assets/fonts/Roboto-Regular.ttf")
          .string();
  CHECK(fm.register_family("roboto",
                           {{400, false, roboto},
                            {700, false, "/no/such/face.ttf"}}));
  CHECK(fm.family_faces("roboto").size() == 1);
  CHECK(fm.resolved_face("roboto", 700, false)->weight == 400);
  CHECK(!fm.register_family("ghost", {{400, false, "/no/such.ttf"}}));
  CHECK(!fm.has_family("ghost"));
}

TEST(an_unregistered_base_keeps_the_old_convention) {
  FontManager fm;
  fm.load_font("plain", Font{});
  fm.load_font("plain@bold", Font{});
  CHECK(fm.resolve_weighted("plain", FontWeight::Bold) == "plain@bold");
  CHECK(fm.resolve_weighted("plain", FontWeight::Regular) == "plain");
  CHECK(!fm.resolved_face("plain", 700, false).has_value());
}

TEST(a_span_names_its_family_and_slant) {
  FontManager fm = mono_and_sans();
  TextSpan code{"x = 1", Color{255, 255, 255, 255}};
  code.face = "mono";
  code.weight = FontWeight::SemiBold;
  CHECK(font_name_for_span(fm, "sans", code) ==
        fm.resolved_face("mono", 600, false)->name);
  TextSpan lean{"quoted", Color{255, 255, 255, 255}};
  lean.italic = true;
  lean.weight = FontWeight::Bold;
  CHECK(font_name_for_span(fm, "sans", lean) ==
        fm.resolved_face("sans", 700, true)->name);
  // No face, no weight, no slant: the label's own, as before.
  TextSpan plain{"plain", Color{255, 255, 255, 255}};
  CHECK(font_name_for_span(fm, "sans@700", plain) == "sans@700");
  // A leaning run in a bold label leans at the label's weight.
  TextSpan just_lean{"lean", Color{255, 255, 255, 255}};
  just_lean.italic = true;
  CHECK(font_name_for_span(fm, "sans", just_lean, FontWeight::Bold) ==
        fm.resolved_face("sans", 700, true)->name);
}

namespace {
// Mono at 20 a character, everything else at 10: a wrap that measured the
// code stretch in the label's face would keep it on one line.
float run_measure(const std::string &s, const TextSpan &run) {
  return static_cast<float>(s.size()) * (run.face == "mono" ? 20.f : 10.f);
}
std::vector<TextSpan> mixed() {
  TextSpan code{"code", Color{255, 255, 255, 255}};
  code.face = "mono";
  TextSpan lean{" lean", Color{255, 255, 255, 255}};
  lean.italic = true;
  return {TextSpan{"run ", Color{255, 255, 255, 255}}, code, lean};
}
} // namespace

TEST(wrap_and_selection_measure_each_stretch_in_its_own_face) {
  const auto lines = uid::wrap_runs_to_width(mixed(), 130.f, run_measure);
  CHECK(lines.size() == 2); // 170 in its own faces, 130 measured plain
  const auto one = uid::wrap_runs_to_width(mixed(), 1e9f, run_measure);
  CHECK(one.size() == 1);
  if (one.size() != 1) return;
  // The face and slant survive slicing.
  bool saw_mono = false, saw_italic = false;
  for (const auto &run : one[0]) {
    saw_mono = saw_mono || run.face == "mono";
    saw_italic = saw_italic || run.italic;
  }
  CHECK(saw_mono && saw_italic);
  float total = 0.f;
  const auto offsets = uid::text_run_offsets(one[0], run_measure, total);
  CHECK_APPROX(total, 40.f + 80.f + 50.f);
  CHECK(offsets.size() == one[0].size());
  // Selection over the mono stretch is mono-wide, and a point in it is the
  // byte under it rather than twice as far along.
  const auto rects = text_selection::selection_rects(
      one, text_selection::Range{4, 8}, Vector2Type{0.f, 0.f}, 20.f,
      run_measure);
  CHECK(rects.size() == 1);
  if (!rects.empty()) {
    CHECK_APPROX(rects[0].x, 40.f);
    CHECK_APPROX(rects[0].width, 80.f);
  }
  CHECK(text_selection::byte_offset_at(one, Vector2Type{80.f, 5.f}, 20.f,
                                       run_measure) == 6);
}

TEST(the_old_weight_measure_still_works) {
  const auto by_weight = [](const std::string &s, FontWeight w) {
    return static_cast<float>(s.size()) *
           (w == FontWeight::Bold ? 20.f : 10.f);
  };
  std::vector<TextSpan> runs{TextSpan{"aa ", Color{255, 255, 255, 255}},
                             TextSpan{"bold", Color{255, 255, 255, 255},
                                      FontWeight::Bold}};
  CHECK(uid::wrap_runs_to_width(runs, 100.f, by_weight).size() == 2);
}

int main() { return ui_test::run_registered_tests("font_family_test"); }
