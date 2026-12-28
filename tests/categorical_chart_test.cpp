// categorical_chart_test.cpp
// A chart over category labels: grouped bars, dashed lines with point
// marks, and a label axis that drops labels rather than overlapping them.
// The geometry is pinned as pure functions in charts.h first, because
// "these labels don't overlap" is a claim about intervals, then the widget
// is rendered for real against the none backend and its draw calls read
// back.

#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/categorical_chart.h>

#include <limits>
#include <set>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {

const Color kGrid{1, 2, 3, 255};
const Color kText{4, 5, 6, 255};
const Color kA{200, 30, 30, 255};
const Color kB{30, 30, 200, 255};
constexpr double kNan = std::numeric_limits<double>::quiet_NaN();

bool same(const Color &c, const Color &wanted) {
  return c.r == wanted.r && c.g == wanted.g && c.b == wanted.b;
}

std::shared_ptr<const CategoricalChartData>
data_of(std::vector<std::string> labels,
        std::vector<CategoricalSeries> series) {
  auto data = std::make_shared<CategoricalChartData>();
  data->labels = std::move(labels);
  data->series = std::move(series);
  return data;
}

CategoricalSeries series_of(const std::string &name,
                            std::vector<double> values, Color color) {
  CategoricalSeries out;
  out.name = name;
  out.values = std::move(values);
  out.color = color;
  return out;
}

CategoricalChartOptions options_for(CategoricalMark mark) {
  CategoricalChartOptions options;
  options.mark = mark;
  options.grid_color = kGrid;
  options.label_color = kText;
  options.show_legend = false;
  return options;
}

void draw_chart(ui_test::ImmTestHarness &h,
                std::shared_ptr<const CategoricalChartData> data,
                CategoricalChartOptions options, float width = 480,
                float height = 220) {
  categorical_chart(h.context(), mk(h.root(), 0), std::move(data),
                    std::move(options),
                    ComponentConfig{}
                        .with_size({pixels(width), pixels(height)})
                        .with_transparent_bg()
                        .with_debug_name("chart"));
  h.render();
}

std::vector<DrawCall> ops(ui_test::ImmTestHarness &h, const std::string &op,
                          const Color &color) {
  std::vector<DrawCall> out;
  for (const auto &call : h.drawn(op))
    if (same(call.color, color))
      out.push_back(call);
  return out;
}

// The plot the widget actually used, read back off its grid lines rather
// than recomputed here, so a test can't agree with itself while disagreeing
// with the drawing.
RectangleType plot_of(ui_test::ImmTestHarness &h) {
  const auto grid = ops(h, "line", kGrid);
  if (grid.empty())
    return {};
  float top = grid.front().rect.y, bottom = top;
  for (const auto &line : grid) {
    top = std::min(top, line.rect.y);
    bottom = std::max(bottom, line.rect.y);
  }
  return {grid.front().rect.x, top, grid.front().rect.width, bottom - top};
}

bool all_finite() {
  for (const auto &call : draw_calls())
    if (!std::isfinite(call.rect.x) || !std::isfinite(call.rect.y) ||
        !std::isfinite(call.rect.width) || !std::isfinite(call.rect.height))
      return false;
  return true;
}

} // namespace

TEST(bar_centres_sit_in_their_bands) {
  // The gap's own acceptance case: labels {"a", "b"} put bar centres at a
  // quarter and three quarters of the plot.
  const auto a = charts::bar_slot(0, 2, 0, 1);
  const auto b = charts::bar_slot(1, 2, 0, 1);
  CHECK_APPROX(static_cast<float>(a.x + a.width / 2), 0.25f);
  CHECK_APPROX(static_cast<float>(b.x + b.width / 2), 0.75f);
  CHECK(a.width > 0 && a.width < 0.5); // a gap between categories

  // Grouped: series stand side by side in order, inside the band, without
  // touching the next category's group.
  const auto first = charts::bar_slot(1, 3, 0, 3);
  const auto second = charts::bar_slot(1, 3, 1, 3);
  const auto third = charts::bar_slot(1, 3, 2, 3);
  const double band_low = 1. / 3, band_high = 2. / 3;
  CHECK(first.x >= band_low && third.x + third.width <= band_high);
  CHECK_APPROX(static_cast<float>(first.x + first.width),
               static_cast<float>(second.x));
  CHECK_APPROX(static_cast<float>(second.x + second.width),
               static_cast<float>(third.x));
  CHECK(first.x < second.x && second.x < third.x);

  // Nonsense in, nothing out.
  CHECK(charts::bar_slot(0, 0, 0, 1).width == 0);
  CHECK(charts::bar_slot(0, 2, 0, 0).width == 0);
  CHECK(charts::bar_slot(5, 2, 0, 1).width == 0);
  CHECK(charts::bar_slot(0, 2, 5, 1).width == 0);
}

TEST(category_positions_for_lines_and_bars) {
  CHECK_APPROX(static_cast<float>(charts::category_fraction(0, 1, false)),
               0.5f);
  CHECK_APPROX(static_cast<float>(charts::category_fraction(0, 1, true)),
               0.5f);
  CHECK_APPROX(static_cast<float>(charts::category_fraction(0, 4, false)),
               0.f);
  CHECK_APPROX(static_cast<float>(charts::category_fraction(3, 4, false)),
               1.f);
  CHECK_APPROX(static_cast<float>(charts::category_fraction(0, 0, true)),
               0.5f);
}

TEST(value_domain_keeps_zero_for_bars_and_room_for_constants) {
  std::optional<charts::ValueDomain> found;
  for (const double v : {5., kNan, 15., std::numeric_limits<double>::infinity()})
    charts::expand_value_domain(found, v);
  CHECK(found && found->low == 5 && found->high == 15);

  const auto bars = charts::finish_value_domain(*found, true);
  CHECK(bars.low == 0 && bars.high == 15);
  const auto lines = charts::finish_value_domain(*found, false);
  CHECK(lines.low == 5 && lines.high == 15);
  // All negative still reaches zero, so the bars hang from the top.
  const auto negative = charts::finish_value_domain({-20, -4}, true);
  CHECK(negative.low == -20 && negative.high == 0);

  const auto constant = charts::finish_value_domain({7, 7}, false);
  CHECK(constant.low < 7 && constant.high > 7);
  CHECK_APPROX(static_cast<float>(charts::value_fraction(7, constant)),
               0.5f);
  const auto huge = charts::finish_value_domain({1e308, 1e308}, false);
  CHECK(huge.low < huge.high);
  CHECK(std::isfinite(charts::value_fraction(1e308, huge)));
  CHECK_APPROX(static_cast<float>(charts::value_fraction(kNan, bars)), 0.5f);
  CHECK(charts::value_fraction(999, bars) == 1);
  CHECK(charts::value_fraction(-999, bars) == 0);
}

TEST(axis_candidates_keep_the_ends) {
  CHECK(charts::axis_label_indices(0).empty());
  CHECK(charts::axis_label_indices(3).size() == 3);
  const auto many = charts::axis_label_indices(100);
  CHECK(many.size() == 8);
  CHECK(many.front() == 0 && many.back() == 99);
  CHECK(std::is_sorted(many.begin(), many.end()));
  CHECK(std::set<std::size_t>(many.begin(), many.end()).size() == many.size());
  CHECK(charts::axis_label_indices(100, 4).size() == 4);
}

TEST(crowded_axis_drops_labels_instead_of_overlapping_them) {
  // Forty long labels in a 300px plot. Whatever survives has to be inside
  // the range and clear of its neighbours by the gap.
  std::vector<charts::AxisCandidate> candidates;
  for (std::size_t i = 0; i < 40; ++i)
    candidates.push_back({i, (static_cast<double>(i) + 0.5) / 40. * 300., 72.});
  const auto placed = charts::place_axis_labels(candidates, 0, 300, 4);
  CHECK(!placed.empty());
  CHECK(placed.size() < candidates.size());
  CHECK(placed.back().index == 39);
  for (std::size_t i = 0; i < placed.size(); ++i) {
    CHECK(placed[i].x - 36 >= 0 && placed[i].x + 36 <= 300);
    if (i > 0)
      CHECK(placed[i].x - 36 >= placed[i - 1].x + 36 + 4 - 0.001);
  }

  // Room for everyone means everyone.
  std::vector<charts::AxisCandidate> roomy;
  for (std::size_t i = 0; i < 5; ++i)
    roomy.push_back({i, 50. + static_cast<double>(i) * 100., 30.});
  CHECK(charts::place_axis_labels(roomy, 0, 500, 4).size() == 5);

  // A label centred on the edge slides inside rather than hanging off it.
  const auto edge = charts::place_axis_labels(
      std::vector<charts::AxisCandidate>{{0, 0., 60.}, {1, 300., 60.}}, 0,
      300, 4);
  CHECK(edge.size() == 2);
  if (edge.size() == 2) {
    CHECK_APPROX(static_cast<float>(edge[0].x), 30.f);
    CHECK_APPROX(static_cast<float>(edge[1].x), 270.f);
  }
  // Wider than the whole axis isn't a label that can be placed.
  CHECK(charts::place_axis_labels(
            std::vector<charts::AxisCandidate>{{0, 50., 400.}}, 0, 300, 4)
            .empty());
  CHECK(charts::place_axis_labels({}, 0, 300, 4).empty());
}

TEST(grouped_bars_draw_side_by_side_from_the_zero_baseline) {
  ui_test::ImmTestHarness h;
  draw_chart(h,
             data_of({"Mon", "Tue", "Wed"},
                     {series_of("Read", {10, -10, 20}, kA),
                      series_of("Unread", {5, 5, 5}, kB)}),
             options_for(CategoricalMark::Bar));
  const RectangleType plot = plot_of(h);
  CHECK(plot.width > 0 && plot.height > 0);
  const auto a = ops(h, "rectangle", kA);
  const auto b = ops(h, "rectangle", kB);
  CHECK(a.size() == 3 && b.size() == 3);
  if (a.size() == 3 && b.size() == 3) {
    for (std::size_t i = 0; i < 3; ++i) {
      CHECK(a[i].rect.x < b[i].rect.x); // series order inside the band
      CHECK_APPROX(a[i].rect.x + a[i].rect.width, b[i].rect.x);
      CHECK(a[i].rect.x >= plot.x);
      CHECK(b[i].rect.x + b[i].rect.width <= plot.x + plot.width + 0.5f);
    }
    // Domain -10..20, so zero sits a third of the way up: the positive bar
    // ends there and the negative one starts there.
    const float zero = plot.y + (1.f - 10.f / 30.f) * plot.height;
    CHECK_APPROX(a[0].rect.y + a[0].rect.height, zero);
    CHECK_APPROX(a[1].rect.y, zero);
    CHECK_APPROX(a[1].rect.y + a[1].rect.height, plot.y + plot.height);
    CHECK_APPROX(a[2].rect.y, plot.y);
  }
  // Category labels are the labels, not numbers.
  std::set<std::string> texts;
  for (const auto &call : ops(h, "text", kText))
    texts.insert(call.text);
  CHECK(texts.count("Mon") && texts.count("Tue") && texts.count("Wed"));
  CHECK(all_finite());
}

TEST(lines_dash_after_the_first_and_mark_their_points) {
  ui_test::ImmTestHarness h;
  draw_chart(h,
             data_of({"Mon", "Tue", "Wed", "Thu"},
                     {series_of("Read", {1, 4, 2, 5}, kA),
                      series_of("Unread", {5, 2, 4, 1}, kB)}),
             options_for(CategoricalMark::Line));
  const auto solid = ops(h, "line", kA);
  const auto dashed = ops(h, "line", kB);
  CHECK(solid.size() == 3);        // one segment per joint
  CHECK(dashed.size() > 6);        // a dash pattern, not a line
  CHECK(ops(h, "circle", kA).size() == 4);
  CHECK(ops(h, "rectangle", kB).size() == 4); // squares
  CHECK(ops(h, "circle", kB).empty());
  for (const auto &segment : dashed) {
    const float length = std::hypot(segment.rect.width, segment.rect.height);
    CHECK(length <= 6.5f); // series 2 dashes are 6px
  }
  CHECK(all_finite());
}

TEST(a_series_can_ask_for_its_own_dash_or_a_solid_line) {
  ui_test::ImmTestHarness h;
  auto second = series_of("Unread", {5, 2, 4, 1}, kB);
  second.dash = std::pair{0.f, 0.f};
  second.point_mark = ChartPointMark::None;
  draw_chart(h,
             data_of({"Mon", "Tue", "Wed", "Thu"},
                     {series_of("Read", {1, 4, 2, 5}, kA), second}),
             options_for(CategoricalMark::Line));
  CHECK(ops(h, "line", kB).size() == 3);
  CHECK(ops(h, "rectangle", kB).empty());
}

TEST(gaps_break_the_line_and_skip_the_bar) {
  {
    ui_test::ImmTestHarness h;
    draw_chart(h, data_of({"a", "b", "c", "d", "e"},
                          {series_of("s", {1, 2, kNan, 4, 5}, kA)}),
               options_for(CategoricalMark::Line));
    // Two runs of two points, and no segment reaching across the gap.
    CHECK(ops(h, "line", kA).size() == 2);
    CHECK(ops(h, "circle", kA).size() == 4);
    CHECK(all_finite());
  }
  {
    ui_test::ImmTestHarness h;
    draw_chart(h, data_of({"a", "b", "c"}, {series_of("s", {1, kNan, 3}, kA)}),
               options_for(CategoricalMark::Bar));
    CHECK(ops(h, "rectangle", kA).size() == 2);
    CHECK(all_finite());
  }
}

TEST(empty_single_and_ragged_data_dont_crash_or_draw_nan) {
  const auto empty_options = options_for(CategoricalMark::Bar);
  {
    ui_test::ImmTestHarness h;
    draw_chart(h, data_of({}, {}), empty_options);
    bool said = false;
    for (const auto &call : h.drawn("text"))
      said |= call.text == "No data";
    CHECK(said);
    CHECK(all_finite());
  }
  {
    ui_test::ImmTestHarness h;
    draw_chart(h, nullptr, empty_options);
    CHECK(all_finite());
  }
  {
    ui_test::ImmTestHarness h;
    draw_chart(h, data_of({"Mon", "Tue"}, {}), empty_options);
    CHECK(ops(h, "rectangle", kA).empty());
    CHECK(all_finite());
  }
  {
    // Series present, but every value a gap.
    ui_test::ImmTestHarness h;
    draw_chart(h, data_of({"Mon"}, {series_of("s", {kNan}, kA)}), empty_options);
    CHECK(ops(h, "rectangle", kA).empty());
    CHECK(all_finite());
  }
  {
    // One category, one bar, in the middle.
    ui_test::ImmTestHarness h;
    draw_chart(h, data_of({"Only"}, {series_of("s", {3}, kA)}), empty_options);
    const RectangleType plot = plot_of(h);
    const auto bars = ops(h, "rectangle", kA);
    CHECK(bars.size() == 1);
    if (bars.size() == 1)
      CHECK_APPROX(bars[0].rect.x + bars[0].rect.width / 2,
                   plot.x + plot.width / 2);
  }
  {
    // One point is a mark with no line to draw.
    ui_test::ImmTestHarness h;
    draw_chart(h, data_of({"Only"}, {series_of("s", {3}, kA)}),
               options_for(CategoricalMark::Line));
    CHECK(ops(h, "circle", kA).size() == 1);
    CHECK(ops(h, "line", kA).empty());
    CHECK(all_finite());
  }
  {
    // Ragged: one series short, one long, labels in the middle.
    ui_test::ImmTestHarness h;
    draw_chart(h,
               data_of({"a", "b", "c"},
                       {series_of("short", {1}, kA),
                        series_of("long", {1, 2, 3, 4, 5}, kB)}),
               empty_options);
    CHECK(ops(h, "rectangle", kA).size() == 1);
    CHECK(ops(h, "rectangle", kB).size() == 3);
    CHECK(all_finite());
  }
  {
    // Constant and zero series keep a plot rather than dividing by zero.
    ui_test::ImmTestHarness h;
    draw_chart(h, data_of({"a", "b"}, {series_of("s", {0, 0}, kA)}),
               empty_options);
    CHECK(all_finite());
    CHECK(plot_of(h).height > 0);
  }
}

TEST(drawn_axis_labels_never_overlap) {
  // The harness measures text at half the font size per character, so the
  // test can rebuild the intervals the widget placed. Twenty-four long
  // labels in a 340px chart is well past what fits.
  std::vector<std::string> labels;
  std::vector<double> values;
  for (int i = 0; i < 24; ++i) {
    labels.push_back(fmt::format("September {:02d}", i + 1));
    values.push_back(1. + i % 7);
  }
  const std::set<std::string> wanted(labels.begin(), labels.end());
  ui_test::ImmTestHarness h;
  draw_chart(h, data_of(labels, {series_of("s", values, kA)}),
             options_for(CategoricalMark::Bar), 340, 200);
  std::vector<std::pair<float, float>> intervals;
  for (const auto &call : ops(h, "text", kText))
    if (wanted.count(call.text))
      intervals.push_back(
          {call.rect.x,
           call.rect.x + static_cast<float>(call.text.size()) * 12.f * 0.5f});
  std::sort(intervals.begin(), intervals.end());
  std::printf("  %zu of 24 axis labels placed in 340px\n", intervals.size());
  CHECK(!intervals.empty());
  CHECK(intervals.size() < 24);
  for (std::size_t i = 0; i < intervals.size(); ++i) {
    CHECK(intervals[i].first >= -0.5f && intervals[i].second <= 340.5f);
    if (i > 0)
      CHECK(intervals[i].first >= intervals[i - 1].second + 4.f - 0.5f);
  }
}

TEST(the_draw_callback_shares_the_data_rather_than_copying_it) {
  auto data = data_of({"Mon", "Tue", "Wed"},
                      {series_of("Read", {1, 2, 3}, kA)});
  const std::weak_ptr<const CategoricalChartData> weak = data;
  const CategoricalSeries *series_address = data->series.data();
  ui_test::ImmTestHarness h;
  categorical_chart(h.context(), mk(h.root(), 0), data,
                    options_for(CategoricalMark::Bar),
                    ComponentConfig{}
                        .with_size({pixels(480), pixels(220)})
                        .with_transparent_bg());
  // The caller drops its pointer before the frame renders. A copied series
  // would still draw, so the assertion that matters is that the very same
  // allocation is the one being kept alive.
  data.reset();
  const auto held = weak.lock();
  CHECK(held != nullptr);
  if (held)
    CHECK(held->series.data() == series_address);
  h.render();
  CHECK(ops(h, "rectangle", kA).size() == 3);
}

TEST(the_legend_sample_carries_the_dash_and_the_mark) {
  ui_test::ImmTestHarness h;
  auto options = options_for(CategoricalMark::Line);
  options.show_legend = true;
  draw_chart(h,
             data_of({"Mon", "Tue"},
                     {series_of("Read", {1, 2}, kA),
                      series_of("Unread", {2, 1}, kB)}),
             options);
  std::set<std::string> texts;
  for (const auto &call : ops(h, "text", kText))
    texts.insert(call.text);
  CHECK(texts.count("Read") && texts.count("Unread"));
  // Two plot marks plus the one in the legend, for each series.
  CHECK(ops(h, "circle", kA).size() == 3);
  CHECK(ops(h, "rectangle", kB).size() == 3);
}

TEST(series_without_a_colour_get_the_palette) {
  ui_test::ImmTestHarness h;
  CategoricalSeries plain;
  plain.name = "plain";
  plain.values = {1, 2};
  draw_chart(h, data_of({"a", "b"}, {plain}), options_for(CategoricalMark::Bar));
  int bars = 0;
  for (const auto &call : h.drawn("rectangle"))
    if (call.color.a != 0)
      ++bars;
  CHECK(bars == 2);
}

int main() {
  return ui_test::run_registered_tests("categorical chart");
}
