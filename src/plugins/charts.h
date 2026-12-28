#pragma once

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace afterhours::charts {

struct Point { double x = 0; double y = 0; };
struct Bounds { double min_x, max_x, min_y, max_y; };

inline bool finite(Point point) { return std::isfinite(point.x) && std::isfinite(point.y); }

inline std::optional<Bounds> bounds(std::span<const Point> points) {
    std::optional<Bounds> result;
    for (const auto point : points) {
        if (!finite(point)) continue;
        if (!result) { result = Bounds{point.x, point.x, point.y, point.y}; continue; }
        result->min_x = std::min(result->min_x, point.x);
        result->max_x = std::max(result->max_x, point.x);
        result->min_y = std::min(result->min_y, point.y);
        result->max_y = std::max(result->max_y, point.y);
    }
    return result;
}

inline Bounds apply_domains(Bounds data, std::optional<std::pair<double, double>> x_domain = {},
                            std::optional<std::pair<double, double>> y_domain = {}) {
    if (x_domain) { data.min_x = std::min(x_domain->first, x_domain->second); data.max_x = std::max(x_domain->first, x_domain->second); }
    if (y_domain) { data.min_y = std::min(y_domain->first, y_domain->second); data.max_y = std::max(y_domain->first, y_domain->second); }
    return data;
}

inline double fraction(double value, double low, double high) {
    if (low == high) return 0.5;
    const double scale = std::max({std::abs(value), std::abs(low), std::abs(high)});
    return std::clamp((value / scale - low / scale) / (high / scale - low / scale), 0., 1.);
}

inline std::optional<std::size_t> nearest_x(std::span<const Point> points, double x) {
    std::optional<std::size_t> result;
    double distance = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (!finite(points[i])) continue;
        const auto candidate = std::abs(points[i].x / 2 - x / 2);
        if (candidate >= distance) continue;
        distance = candidate;
        result = i;
    }
    return result;
}

// ---------------------------------------------------------------------------
// Categorical plots: the x axis is labels ("Mon", "Tue"), not numbers, so
// position comes from which label a value sits under rather than from a
// numeric extent. Everything here is pure geometry over fractions and
// measured widths, which keeps it testable without a font or a backend;
// ui/line_chart.h's sibling categorical_chart.h is the widget that draws it.

struct ValueDomain { double low, high; };

// Fold one value into a domain being built. Nonfinite values are gaps in the
// data, not extremes of it, so they never widen the axis.
inline void expand_value_domain(std::optional<ValueDomain> &domain, double value) {
    if (!std::isfinite(value)) return;
    if (!domain) { domain = ValueDomain{value, value}; return; }
    domain->low = std::min(domain->low, value);
    domain->high = std::max(domain->high, value);
}

// The domain a plot should actually use. Bars need zero on the axis because
// their length is the value, and a bar cut off at an arbitrary floor reads as
// a different number; lines don't, so they keep the data's own extent. A
// constant series gets room around itself rather than a division by zero,
// including at magnitudes where half a unit rounds away.
inline ValueDomain finish_value_domain(ValueDomain domain, bool include_zero) {
    if (!std::isfinite(domain.low) || !std::isfinite(domain.high)) return {0, 1};
    if (domain.low > domain.high) std::swap(domain.low, domain.high);
    if (include_zero) {
        domain.low = std::min(0., domain.low);
        domain.high = std::max(0., domain.high);
    }
    if (domain.low == domain.high) {
        const double low = domain.low - 0.5, high = domain.high + 0.5;
        if (low < domain.low || high > domain.high) {
            domain.low = std::isfinite(low) ? low : domain.low;
            domain.high = std::isfinite(high) ? high : domain.high;
        } else {
            domain.low = std::nextafter(domain.low, -std::numeric_limits<double>::infinity());
            domain.high = std::nextafter(domain.high, std::numeric_limits<double>::infinity());
        }
    }
    return domain;
}

// Where a value sits between the domain's ends, clamped to the plot. A gap
// has no position; callers skip nonfinite values, and 0.5 keeps a caller
// that forgot from putting NaN into a draw call.
inline double value_fraction(double value, ValueDomain domain) {
    if (!std::isfinite(value)) return 0.5;
    return fraction(value, domain.low, domain.high);
}

// The centre of one category, as a fraction of the plot width. Bars own a
// band each, so their centres sit inside the plot and two categories centre
// at a quarter and three quarters. Line points have no width to house, so
// they spread edge to edge instead, with a lone category in the middle.
inline double category_fraction(std::size_t index, std::size_t categories, bool banded) {
    if (categories == 0) return 0.5;
    index = std::min(index, categories - 1);
    if (banded) return (static_cast<double>(index) + 0.5) / static_cast<double>(categories);
    if (categories == 1) return 0.5;
    return static_cast<double>(index) / static_cast<double>(categories - 1);
}

// One bar's slice of its category's band, as fractions of the plot width.
// Series stand side by side in series order, so position inside the band
// says which series a bar belongs to and colour isn't carrying it alone.
// `band_fill` is how much of the band the group uses; the rest is the gap
// that keeps neighbouring categories from reading as one block.
struct BarSlot { double x = 0; double width = 0; };

inline BarSlot bar_slot(std::size_t category, std::size_t categories,
                        std::size_t series, std::size_t series_count,
                        double band_fill = 0.8) {
    if (categories == 0 || series_count == 0 || category >= categories || series >= series_count)
        return {};
    band_fill = std::clamp(band_fill, 0., 1.);
    const double band = 1. / static_cast<double>(categories);
    const double group = band * band_fill;
    const double width = group / static_cast<double>(series_count);
    return {category_fraction(category, categories, true) - group / 2 +
                static_cast<double>(series) * width,
            width};
}

// At most `max_labels` axis candidates, spread evenly and always including
// both ends. This is only the thinning by count; place_axis_labels below does
// the thinning by measured width, because eight short labels fit where eight
// long ones don't.
inline std::vector<std::size_t> axis_label_indices(std::size_t categories,
                                                   std::size_t max_labels = 8) {
    std::vector<std::size_t> out;
    if (categories == 0 || max_labels == 0) return out;
    if (categories <= max_labels) {
        for (std::size_t i = 0; i < categories; ++i) out.push_back(i);
        return out;
    }
    if (max_labels == 1) return {0};
    for (std::size_t k = 0; k < max_labels; ++k)
        out.push_back(static_cast<std::size_t>(std::round(
            static_cast<double>(k) * static_cast<double>(categories - 1) /
            static_cast<double>(max_labels - 1))));
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

struct AxisCandidate {
    std::size_t index = 0;
    double x = 0;     // centre the label would like, in the caller's units
    double width = 0; // measured, in the same units
};
struct AxisSpot {
    std::size_t index = 0;
    double x = 0; // centre it got
};

// Place measured axis labels so none overlap: each is centred on its mark and
// slid inward to stay inside [lo, hi], the last and first are placed before
// the middles (the ends are what a reader orientates by), and a middle label
// only appears where it clears both neighbours by `gap`. A crowded axis
// therefore loses labels instead of stacking them into a smear, which is the
// failure every hand-rolled version of this ships first. A label wider than
// the whole range can't be placed honestly, so it's dropped.
inline std::vector<AxisSpot> place_axis_labels(std::span<const AxisCandidate> candidates,
                                               double lo, double hi, double gap) {
    struct Spot { std::size_t index; double x, l, h; };
    const auto clamped = [&](const AxisCandidate &c) -> std::optional<Spot> {
        if (!std::isfinite(c.x) || !std::isfinite(c.width) || c.width < 0 || c.width > hi - lo)
            return std::nullopt;
        const double half = c.width / 2;
        const double x = std::clamp(c.x, lo + half, hi - half);
        return Spot{c.index, x, x - half, x + half};
    };
    std::vector<AxisSpot> out;
    if (candidates.empty() || !(hi > lo)) return out;
    gap = std::max(0., gap);
    std::optional<Spot> first =
        candidates.size() > 1 ? clamped(candidates.front()) : std::nullopt;
    const std::optional<Spot> last = clamped(candidates.back());
    if (!last) {
        if (first) out.push_back({first->index, first->x});
        return out;
    }
    std::vector<Spot> placed;
    if (first) {
        const double half = (first->h - first->l) / 2;
        const double room = last->l - gap - half;
        if (first->x > room) first = Spot{first->index, room, room - half, room + half};
        if (first->l >= lo) placed.push_back(*first);
    }
    double previous_high = placed.empty() ? lo - gap : placed.back().h;
    for (std::size_t i = 1; i + 1 < candidates.size(); ++i) {
        const auto spot = clamped(candidates[i]);
        if (!spot) continue;
        if (spot->l >= previous_high + gap && spot->h + gap <= last->l) {
            placed.push_back(*spot);
            previous_high = spot->h;
        }
    }
    placed.push_back(*last);
    for (const Spot &spot : placed) out.push_back({spot.index, spot.x});
    return out;
}

}
