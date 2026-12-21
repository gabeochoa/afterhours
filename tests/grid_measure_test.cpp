// grid_measure_test.cpp
// A table's columns are as wide as their widest cell, and the grid could
// only be told widths, so apps split the lane evenly and ellipsized the
// column that needed the room. These pin the measurement that discovers the
// tracks instead.
//
// The harness measures text at half the font size per character, so a
// 16px cell is 8px a character and every expectation below can be worked
// out by hand. That's the point of measuring through the library's own
// cache: in a real app the same call returns the real face's advances.

#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/grid.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

// 16px text, 6px of inset a side: "shard" is 5*8 + 12 = 52.
ComponentConfig style() {
  return ComponentConfig{}.with_font_size(pixels(16)).with_text_inset(6.f, 0.f);
}

ComponentConfig cell(const std::string &text) {
  ComponentConfig out = style();
  out.with_label(text);
  return out;
}

} // namespace

TEST(the_widest_cell_sets_the_column) {
  ImmTestHarness h;
  const auto tracks = grid_measure_columns(
      {{"Shard", "Description", "Rows"},
       {"shard-0007", "the digest job that runs after the nightly rollup", "12"},
       {"shard-0042", "short", "1,204"}},
      style());
  CHECK(tracks.size() == 3);
  if (tracks.size() != 3)
    return;
  std::printf("  tracks %.0f %.0f %.0f\n", tracks[0].value, tracks[1].value,
              tracks[2].value);
  CHECK(tracks[0].dim == Dim::Pixels);
  CHECK_APPROX(tracks[0].value, 10.f * 8 + 12);  // shard-0007, not "Shard"
  CHECK_APPROX(tracks[2].value, 5.f * 8 + 12);   // 1,204
  // The narrow columns stay narrow and the sentence gets the cap, which is
  // the whole difference from splitting the lane three ways.
  CHECK(tracks[0].value < tracks[1].value);
  CHECK(tracks[2].value < tracks[0].value);
}

TEST(one_sentence_cannot_take_the_lane) {
  ImmTestHarness h;
  const std::string sentence(200, 'x');
  const auto capped =
      grid_measure_columns({{"a", sentence}, {"b", "c"}}, style());
  CHECK(capped.size() == 2);
  if (capped.size() == 2) {
    CHECK_APPROX(capped[1].value, GridMeasureOptions{}.max_column_px);
    CHECK(capped[0].value < 40.f);
  }
  GridMeasureOptions roomy;
  roomy.max_column_px = 0.f; // no cap
  const auto uncapped =
      grid_measure_columns({{"a", sentence}}, style(), roomy);
  CHECK(uncapped.size() == 2);
  if (uncapped.size() == 2)
    CHECK_APPROX(uncapped[1].value, 200.f * 8 + 12);

  GridMeasureOptions tight;
  tight.max_column_px = 100.f;
  const auto tight_tracks =
      grid_measure_columns({{"a", sentence}}, style(), tight);
  if (tight_tracks.size() == 2)
    CHECK_APPROX(tight_tracks[1].value, 100.f);
}

TEST(the_inset_the_renderer_reserves_is_in_the_track) {
  ImmTestHarness h;
  ComponentConfig roomy =
      ComponentConfig{}.with_font_size(pixels(16)).with_text_inset(20.f, 0.f);
  const auto tracks = grid_measure_columns({{"shard"}}, roomy);
  const auto plain = grid_measure_columns({{"shard"}}, style());
  CHECK(tracks.size() == 1 && plain.size() == 1);
  if (tracks.size() == 1 && plain.size() == 1) {
    CHECK_APPROX(tracks[0].value, 5.f * 8 + 40);
    CHECK_APPROX(tracks[0].value - plain[0].value, 28.f);
  }
  // Extra room is the caller's to ask for on top of that.
  GridMeasureOptions options;
  options.extra_px = 10.f;
  const auto extra = grid_measure_columns({{"shard"}}, style(), options);
  if (extra.size() == 1 && plain.size() == 1)
    CHECK_APPROX(extra[0].value - plain[0].value, 10.f);
}

TEST(borders_count_unless_you_say_they_shouldnt) {
  ImmTestHarness h;
  ComponentConfig bordered = style();
  bordered.with_border(Color{80, 80, 80, 255}, 2.f);
  const auto plain = grid_measure_columns({{"shard"}}, style());
  const auto with_border = grid_measure_columns({{"shard"}}, bordered);
  CHECK(plain.size() == 1 && with_border.size() == 1);
  if (plain.size() == 1 && with_border.size() == 1)
    CHECK_APPROX(with_border[0].value - plain[0].value, 4.f);

  GridMeasureOptions ignore;
  ignore.count_border = false;
  const auto ignored = grid_measure_columns({{"shard"}}, bordered, ignore);
  if (ignored.size() == 1 && plain.size() == 1)
    CHECK_APPROX(ignored[0].value, plain[0].value);
}

TEST(padding_on_a_label_doesnt_widen_its_column) {
  // The renderer draws a leaf label into the box minus text_inset and warns
  // that its padding does nothing, so charging the column for padding would
  // make it wider than the text needs.
  ImmTestHarness h;
  ComponentConfig padded = style();
  padded.with_padding(Padding::all(pixels(30)));
  const auto plain = grid_measure_columns({{"shard"}}, style());
  const auto tracks = grid_measure_columns({{"shard"}}, padded);
  if (plain.size() == 1 && tracks.size() == 1)
    CHECK_APPROX(tracks[0].value, plain[0].value);
}

TEST(empty_single_and_ragged_tables) {
  ImmTestHarness h;
  CHECK(grid_measure_columns(std::vector<std::vector<std::string>>{}, style())
            .empty());
  CHECK(grid_measure_columns({{}}, style()).empty());

  const auto single = grid_measure_columns({{"only"}}, style());
  CHECK(single.size() == 1);
  if (single.size() == 1)
    CHECK_APPROX(single[0].value, 4.f * 8 + 12);

  // A column nobody voted in gets the floor rather than collapsing, and a
  // ragged row doesn't lose the columns past its end.
  const auto ragged =
      grid_measure_columns({{"a"}, {"bb", "", "ccc"}}, style());
  CHECK(ragged.size() == 3);
  if (ragged.size() == 3) {
    CHECK_APPROX(ragged[1].value, GridMeasureOptions{}.min_column_px);
    CHECK_APPROX(ragged[2].value, 3.f * 8 + 12);
  }
  const auto all_empty = grid_measure_columns({{"", ""}}, style());
  CHECK(all_empty.size() == 2);
  if (all_empty.size() == 2)
    CHECK_APPROX(all_empty[0].value, GridMeasureOptions{}.min_column_px);

  GridMeasureOptions floor;
  floor.min_column_px = 64.f;
  const auto floored = grid_measure_columns({{"a"}}, style(), floor);
  if (floored.size() == 1)
    CHECK_APPROX(floored[0].value, 64.f);
  // A cap below the floor wins, since a lane that tight has already decided.
  floor.max_column_px = 40.f;
  const auto squeezed = grid_measure_columns({{"a"}}, style(), floor);
  if (squeezed.size() == 1)
    CHECK_APPROX(squeezed[0].value, 40.f);
}

TEST(a_cell_with_its_own_width_keeps_it_and_flexible_cells_dont_vote) {
  ImmTestHarness h;
  ComponentConfig fixed = cell("x");
  fixed.with_size({pixels(180), pixels(32)});
  CHECK_APPROX(grid_measure_cell(fixed), 180.f);

  ComponentConfig filler = cell("a very long label that wants the leftovers");
  filler.with_size({expand(), pixels(32)});
  CHECK_APPROX(grid_measure_cell(filler), 0.f);
  ComponentConfig share = cell("a very long label that wants a share");
  share.with_size({percent(0.5f), pixels(32)});
  CHECK_APPROX(grid_measure_cell(share), 0.f);
  CHECK_APPROX(grid_measure_cell(style()), 0.f); // no label at all

  // The long flexible cell therefore doesn't drag its column wide.
  const auto tracks =
      grid_measure_columns({{cell("shard"), filler}, {cell("s"), cell("ok")}});
  CHECK(tracks.size() == 2);
  if (tracks.size() == 2)
    CHECK_APPROX(tracks[1].value, GridMeasureOptions{}.min_column_px > 28.f
                                      ? GridMeasureOptions{}.min_column_px
                                      : 28.f);
}

TEST(every_cell_measures_in_its_own_font_size) {
  ImmTestHarness h;
  ComponentConfig header =
      ComponentConfig{}.with_font_size(pixels(32)).with_text_inset(6.f, 0.f);
  header.with_label("Shard");
  const auto tracks = grid_measure_columns({{header}, {cell("shard-0007")}});
  CHECK(tracks.size() == 1);
  // The header is 5 characters at twice the size, so it beats ten at 16px.
  if (tracks.size() == 1)
    CHECK_APPROX(tracks[0].value, 5.f * 16 + 12);
  // Multi-line cells are as wide as their widest line, not the joined string.
  CHECK_APPROX(grid_measure_cell(cell("short\na much longer second line")),
               25.f * 8 + 12);
}

TEST(the_tracks_sum_to_what_the_table_needs) {
  ImmTestHarness h;
  const auto tracks = grid_measure_columns(
      {{"Shard", "Rows"}, {"shard-0007", "1,204"}}, style());
  CHECK_APPROX(grid_tracks_width(tracks), 92.f + 52.f);
  CHECK_APPROX(grid_tracks_width(tracks, 8.f), 92.f + 52.f + 8.f);
  CHECK_APPROX(grid_tracks_width({}, 8.f), 0.f);
  CHECK_APPROX(grid_tracks_width({pixels(10)}, 8.f), 10.f);
}

TEST(a_measured_table_lays_out_with_those_columns) {
  ImmTestHarness h;
  const std::vector<std::vector<std::string>> rows{
      {"Shard", "Description", "Rows"},
      {"shard-0007", "the nightly digest rollup", "12"},
      {"shard-0042", "short", "1,204"}};
  GridMeasureOptions options;
  options.max_column_px = 240.f;
  const auto tracks = grid_measure_columns(rows, style(), options);
  const float total = grid_tracks_width(tracks);
  auto tbl = grid(h.context(), mk(h.root(), 0),
                  GridConfig{}.with_rows(3).with_cols(3).with_col_widths(tracks),
                  ComponentConfig{}
                      .with_size(ComponentSize{pixels(total), pixels(96)})
                      .with_debug_name("tbl"));
  for (int r = 0; r < 3; r++)
    for (int c = 0; c < 3; c++) {
      ComponentConfig one = style();
      one.with_label(rows[static_cast<std::size_t>(r)]
                         [static_cast<std::size_t>(c)])
          .with_debug_name(fmt::format("cell_{}_{}", r, c));
      grid_cell(h.context(), tbl, r, c, one);
    }
  h.layout_only();

  for (int c = 0; c < 3; c++) {
    UIComponent *top = h.find(fmt::format("cell_0_{}", c));
    UIComponent *bottom = h.find(fmt::format("cell_2_{}", c));
    CHECK(top != nullptr && bottom != nullptr);
    if (!top || !bottom)
      continue;
    // The measured track is the laid-out width, and the column still lines
    // up across rows, which is the property the grid exists for.
    CHECK_APPROX(top->rect().width, tracks[static_cast<std::size_t>(c)].value);
    CHECK_APPROX(top->rect().x, bottom->rect().x);
  }
  // The widest cell in column 0 fits its own text rather than ellipsizing.
  UIComponent *shard = h.find("cell_1_0");
  if (shard)
    CHECK(shard->rect().width >= 10.f * 8 + 12 - 0.5f);
}

TEST(declared_and_equal_columns_are_untouched) {
  {
    ImmTestHarness h;
    auto tbl = grid(h.context(), mk(h.root(), 0),
                    GridConfig{}.with_rows(1).with_cols(3).with_col_widths(
                        {pixels(60), pixels(200), pixels(40)}),
                    ComponentConfig{}.with_size(
                        ComponentSize{pixels(300), pixels(32)}));
    CHECK_APPROX(grid_track(tbl, 0).x_axis.value, 60.f);
    CHECK_APPROX(grid_track(tbl, 1).x_axis.value, 200.f);
    CHECK_APPROX(grid_track(tbl, 0, 2).x_axis.value, 260.f);
    CHECK(grid_track(tbl, 99).x_axis.dim == Dim::Expand);
  }
  {
    ImmTestHarness h;
    auto tbl = grid(h.context(), mk(h.root(), 0),
                    GridConfig{}.with_rows(1).with_cols(4),
                    ComponentConfig{}.with_size(
                        ComponentSize{pixels(400), pixels(32)}));
    CHECK(grid_track(tbl, 2).x_axis.dim == Dim::Expand);
    CHECK_APPROX(grid_track(tbl, 0, 2).x_axis.value, 2.f);
  }
}

int main() { return ui_test::run_registered_tests("grid measured tracks"); }
