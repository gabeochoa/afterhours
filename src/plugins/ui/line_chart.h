#pragma once

#include "../../config.h"
#include "../charts.h"
#include "imm_components.h"

namespace afterhours::ui::imm {

struct ChartSeries {
    std::string name;
    std::vector<charts::Point> points;
    Color color;
};

struct LineChartOptions {
    std::string unit;
    std::optional<std::size_t> selected_index;
    float label_font_size = 12;
    std::optional<std::pair<std::size_t, std::size_t>> selected_range;
    float stroke_width = 2;
    bool show_hover = true;
    std::optional<std::pair<double, double>> x_domain;
    std::optional<std::pair<double, double>> y_domain;
    std::optional<Color> grid_color;
    std::optional<Color> label_color;
};

inline RectangleType chart_plot_bounds(RectangleType rect, float label_size) {
    const float left = std::max(58.f, label_size * 4.f + 10.f);
    const float vertical = std::max(28.f, label_size + 12.f);
    return {rect.x + left, rect.y + vertical, rect.width - left - 16, rect.height - vertical * 2};
}

ElementResult line_chart(UIContextCore &ctx, EntityParent parent,
                         std::vector<ChartSeries> series,
                         LineChartOptions options = {},
                         ComponentConfig config = {});

inline ElementResult line_chart(HasUIContext auto &ctx, EntityParent parent,
                                std::vector<ChartSeries> series,
                                LineChartOptions options = {},
                                ComponentConfig config = {}) {
  return line_chart(ctx.core(), parent, std::move(series), std::move(options),
                    std::move(config));
}

}

#ifndef AH_COMPILED
#include "line_chart_impl.h"
#endif
