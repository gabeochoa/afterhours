#pragma once

#include "../polyline.h"
#include "line_chart.h"

#include <memory>

namespace afterhours::ui::imm {

// Category labels, bars or lines. Never colour alone: bar order, dashes,
// alternating point marks carry series identity.

enum class CategoricalMark { Bar, Line };

enum class ChartPointMark { Automatic, Circle, Square, None };

struct CategoricalSeries {
  std::string name;
  // By label index; nonfinite is a gap (line breaks).
  std::vector<double> values;
  // Transparent = palette.
  Color color{0, 0, 0, 0};
  // Unset automatic; {0,0} solid.
  std::optional<std::pair<float, float>> dash;
  ChartPointMark point_mark = ChartPointMark::Automatic;
};

struct CategoricalChartData {
  std::vector<std::string> labels;
  std::vector<CategoricalSeries> series;
};

struct CategoricalChartOptions {
  CategoricalMark mark = CategoricalMark::Bar;
  float label_font_size = 12;
  float stroke_width = 2;
  bool show_legend = true;
  std::size_t max_axis_labels = 8;
  std::optional<std::pair<double, double>> y_domain;
  std::optional<Color> grid_color;
  std::optional<Color> label_color;
  std::string empty_text = "No data";
};

namespace categorical_chart_detail {

inline Color palette_color(std::size_t series) {
  static constexpr Color colors[] = {
      {66, 133, 244, 255},  {219, 68, 55, 255},  {15, 157, 88, 255},
      {244, 160, 0, 255},   {171, 71, 188, 255}, {0, 172, 193, 255},
      {255, 112, 67, 255},  {124, 179, 66, 255},
  };
  return colors[series % (sizeof(colors) / sizeof(colors[0]))];
}

inline Color series_color(const CategoricalSeries &series, std::size_t index) {
  return series.color.a == 0 ? palette_color(index) : series.color;
}

inline std::pair<float, float> series_dash(const CategoricalSeries &series,
                                           std::size_t index) {
  if (series.dash)
    return *series.dash;
  if (index == 0)
    return {0.f, 0.f};
  return {static_cast<float>(index + 2) * 2.f, 3.f};
}

inline ChartPointMark point_mark(const CategoricalSeries &series,
                                 std::size_t index) {
  if (series.point_mark != ChartPointMark::Automatic)
    return series.point_mark;
  return index % 2 == 0 ? ChartPointMark::Circle : ChartPointMark::Square;
}

inline void draw_point(Vector2Type at, float radius, Color color,
                       ChartPointMark mark) {
  if (mark == ChartPointMark::Circle)
    draw_circle_v(at, radius, color);
  else if (mark == ChartPointMark::Square)
    draw_rectangle({at.x - radius, at.y - radius, radius * 2, radius * 2},
                   color);
}

} // namespace categorical_chart_detail

// Shared data: config clones cost a refcount, not series copies. Null
// draws empty text.
inline ElementResult
categorical_chart(HasUIContext auto &ctx, EntityParent parent,
                  std::shared_ptr<const CategoricalChartData> data,
                  CategoricalChartOptions options = {},
                  ComponentConfig config = {}) {
  namespace chart_detail = categorical_chart_detail;
  const auto *fonts = EntityHelper::get_singleton_cmp<FontManager>();
  const auto font = fonts ? fonts->get_active_font() : get_default_font();
  const auto text_color = options.label_color.value_or(
      ctx.theme.from_usage(Theme::Usage::Font));
  const auto grid_color = options.grid_color.value_or(
      ctx.theme.from_usage(Theme::Usage::Secondary));
  if (config.size.is_default)
    config.with_size({pixels(480), pixels(220)});
  config.with_on_draw_fg([data = std::move(data),
                          options = std::move(options), font, text_color,
                          grid_color](RectangleType rect) {
    if (rect.width < 120 || rect.height < 90)
      return;
    const float label_size = std::max(1.f, options.label_font_size);
    const auto draw_text = [font](const char *text, float x, float y,
                                  float size, Color color) {
      draw_text_ex(font, text, {x, y}, size, 1, color);
    };
    // Same spacing as draw_text, or placement measures wrong.
    const auto text_width = [font](const std::string &text, float size) {
      return measure_text(font, text.c_str(), size, 1).x;
    };
    const RectangleType plot = chart_plot_bounds(rect, label_size);
    if (plot.width <= 0 || plot.height <= 0)
      return;

    const bool bars = options.mark == CategoricalMark::Bar;
    std::optional<charts::ValueDomain> found;
    if (data)
      for (const auto &series : data->series)
        for (std::size_t i = 0;
             i < std::min(series.values.size(), data->labels.size()); ++i)
          charts::expand_value_domain(found, series.values[i]);
    if (!data || data->labels.empty() || !found) {
      if (!options.empty_text.empty())
        draw_text(options.empty_text.c_str(), plot.x, plot.y,
                  std::max(14.f, label_size), text_color);
      return;
    }
    const charts::ValueDomain domain =
        options.y_domain
            ? charts::finish_value_domain(
                  {options.y_domain->first, options.y_domain->second}, false)
            : charts::finish_value_domain(*found, bars);

    const auto category_x = [&](std::size_t i) {
      return plot.x + static_cast<float>(charts::category_fraction(
                          i, data->labels.size(), bars)) *
                          plot.width;
    };
    const auto value_y = [&](double value) {
      return plot.y +
             (1.f - static_cast<float>(charts::value_fraction(value, domain))) *
                 plot.height;
    };

    for (int tick = 0; tick <= 4; ++tick) {
      const double f = static_cast<double>(tick) / 4.;
      const float y = plot.y + (1.f - static_cast<float>(f)) * plot.height;
      draw_line_ex({plot.x, y}, {plot.x + plot.width, y}, 1, grid_color);
      const auto text =
          fmt::format("{:.3g}", domain.low * (1. - f) + domain.high * f);
      draw_text(text.c_str(), plot.x - 6 - text_width(text, label_size),
                y - label_size * 0.5f, label_size, text_color);
    }
    if (domain.low < 0 && domain.high > 0) {
      const float y = value_y(0);
      draw_line_ex({plot.x, y}, {plot.x + plot.width, y}, 1.5f, text_color);
    }

    std::vector<charts::AxisCandidate> candidates;
    for (const std::size_t i : charts::axis_label_indices(
             data->labels.size(), options.max_axis_labels))
      candidates.push_back(
          {i, category_x(i), text_width(data->labels[i], label_size)});
    for (const auto &spot : charts::place_axis_labels(
             candidates, rect.x, rect.x + rect.width, 4.)) {
      const std::string &label = data->labels[spot.index];
      draw_text(label.c_str(),
                static_cast<float>(spot.x) - text_width(label, label_size) / 2,
                plot.y + plot.height + 6, label_size, text_color);
    }

    const float stroke = std::max(1.f, options.stroke_width);
    const float radius = std::max(2.5f, stroke + 1.f);
    if (options.show_legend) {
      float x = plot.x;
      const float y = rect.y + 5;
      for (std::size_t si = 0; si < data->series.size(); ++si) {
        const auto &series = data->series[si];
        if (series.name.empty())
          continue;
        const float sample = bars ? 12.f : 22.f;
        const float needed = sample + 5 + text_width(series.name, label_size);
        if (x + needed > rect.x + rect.width)
          break;
        const Color color = chart_detail::series_color(series, si);
        const float middle = y + label_size * 0.5f;
        if (bars) {
          draw_rectangle({x, middle - 5, sample, 10}, color);
        } else {
          const auto [dash, gap] = chart_detail::series_dash(series, si);
          const std::vector<Vector2Type> line{{x, middle}, {x + sample, middle}};
          if (dash > 0)
            polyline::draw_dashed(line, stroke, color, dash, gap);
          else
            draw_line_ex(line.front(), line.back(), stroke, color);
          chart_detail::draw_point({x + sample / 2, middle}, radius, color,
                             chart_detail::point_mark(series, si));
        }
        draw_text(series.name.c_str(), x + sample + 5, y, label_size,
                  text_color);
        x += needed + 16;
      }
    }

    for (std::size_t si = 0; si < data->series.size(); ++si) {
      const auto &series = data->series[si];
      const Color color = chart_detail::series_color(series, si);
      const std::size_t count =
          std::min(series.values.size(), data->labels.size());
      if (bars) {
        const float base = value_y(0);
        for (std::size_t i = 0; i < count; ++i) {
          if (!std::isfinite(series.values[i]))
            continue;
          const auto slot = charts::bar_slot(i, data->labels.size(), si,
                                             data->series.size());
          const float at = value_y(series.values[i]);
          draw_rectangle(
              {plot.x + static_cast<float>(slot.x) * plot.width,
               std::min(base, at), static_cast<float>(slot.width) * plot.width,
               std::fabs(base - at)},
              color);
        }
        continue;
      }
      // Per unbroken run, so dash phase crosses joints, not gaps.
      const auto [dash, gap] = chart_detail::series_dash(series, si);
      std::vector<Vector2Type> run;
      const auto flush = [&] {
        if (run.size() >= 2) {
          if (dash > 0)
            polyline::draw_dashed(run, stroke, color, dash, gap);
          else
            for (std::size_t k = 1; k < run.size(); ++k)
              draw_line_ex(run[k - 1], run[k], stroke, color);
        }
        run.clear();
      };
      std::vector<Vector2Type> points;
      for (std::size_t i = 0; i < count; ++i) {
        if (!std::isfinite(series.values[i])) {
          flush();
          continue;
        }
        const Vector2Type at{category_x(i), value_y(series.values[i])};
        run.push_back(at);
        points.push_back(at);
      }
      flush();
      for (const Vector2Type at : points)
        chart_detail::draw_point(at, radius, color, chart_detail::point_mark(series, si));
    }
  });
  return div(ctx, parent, config);
}

} // namespace afterhours::ui::imm
